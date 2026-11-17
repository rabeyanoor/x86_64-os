#include <gui/session.h>
#include <process/signal.h>
#include <mm/mmap.h>
#include <process/process.h>
#include <process/scheduler.h>
#include <process/elf.h>
#include <kernel/syscall.h>
#include <arch/io.h>
#include <arch/cpu.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <kernel/printk.h>
#include <drivers/timer.h>
#include <net/net.h>
#include <gui/window_manager.h>
#include <sync/umutex.h>
#include <drivers/tty.h>

static struct process *procs;
static int next_pid = 1;

struct process *process_current(void) {
    struct thread *t = thread_current();
    return t ? t->proc : 0;
}

int thread_killed(struct thread *t) {
    return t && t->proc && (t->proc->killed || (t->proc->sig_pending & ~t->proc->sig_mask));
}

struct process *process_first(void) {
    return procs;
}

struct process *process_find(int pid) {
    for (struct process *p = procs; p; p = p->next)
        if (p->pid == pid)
            return p;
    return 0;
}

static void user_start(void *arg) {
    struct process *p = arg;
    enter_user(p->entry, p->user_rsp, p->argc, p->argv);
}

static int write_user(uint64_t *pml4, uint64_t va, const void *src, uint64_t n) {
    const uint8_t *s = src;
    while (n) {
        uint64_t phys = vmm_translate(pml4, va);
        if (!phys)
            return -1;
        uint64_t chunk = PAGE_SIZE - (va & 0xFFF);
        if (chunk > n)
            chunk = n;
        memcpy(PHYS_TO_VIRT(phys), s, chunk);
        va += chunk;
        s += chunk;
        n -= chunk;
    }
    return 0;
}

static int setup_stack(uint64_t *pml4, int argc, const char *const *argv, uint64_t *rsp, uint64_t *argv_out) {
    for (int i = 1; i <= STACK_EAGER; i++) {
        uint64_t phys = pmm_alloc();
        if (!phys || !vmm_map_in(pml4, STACK_TOP - i * PAGE_SIZE, phys, PTE_USER | PTE_WRITE | PTE_NX))
            return -1;
    }
    uint64_t sp = STACK_TOP;
    uint64_t ptrs[MAX_ARGS + 1];
    for (int i = argc - 1; i >= 0; i--) {
        uint64_t len = strlen(argv[i]) + 1;
        sp -= len;
        if (write_user(pml4, sp, argv[i], len))
            return -1;
        ptrs[i] = sp;
    }
    ptrs[argc] = 0;
    sp &= ~0xFUL;
    sp -= (argc + 1) * 8;
    sp &= ~0xFUL;
    if (write_user(pml4, sp, ptrs, (argc + 1) * 8))
        return -1;
    *argv_out = sp;
    *rsp = sp - 8;
    return 0;
}

struct image {
    uint64_t *pml4;
    uint64_t entry, top, rsp, argv;
    int64_t owner;
    int linux_abi;
};

static int setup_linux_stack(uint64_t *pml4, int argc, const char *const *argv, const struct elf_info *e,
                             uint32_t uid, uint64_t *rsp, uint64_t *argv_out) {
    for (int i = 1; i <= STACK_EAGER; i++) {
        uint64_t phys = pmm_alloc();
        if (!phys || !vmm_map_in(pml4, STACK_TOP - i * PAGE_SIZE, phys, PTE_USER | PTE_WRITE | PTE_NX))
            return -1;
    }
    struct process *cur = process_current();
    char home[PATH_MAX + 8], pwd[PATH_MAX + 8];
    const char *h = session_home();
    ksnprintf(home, sizeof home, "HOME=%s", h && h[0] ? h : "/");
    ksnprintf(pwd, sizeof pwd, "PWD=%s", cur ? cur->cwd : "/");
    const char *env[] = { "PATH=/bin", home, pwd, "TERM=linux", "SHELL=/bin/shell" };
    int envc = (int)(sizeof env / sizeof *env);
    uint64_t sp = STACK_TOP, argp[MAX_ARGS], envp[8];
    for (int i = argc - 1; i >= 0; i--) {
        uint64_t len = strlen(argv[i]) + 1;
        sp -= len;
        if (write_user(pml4, sp, argv[i], len))
            return -1;
        argp[i] = sp;
    }
    for (int i = envc - 1; i >= 0; i--) {
        uint64_t len = strlen(env[i]) + 1;
        sp -= len;
        if (write_user(pml4, sp, env[i], len))
            return -1;
        envp[i] = sp;
    }
    sp -= 8;
    uint64_t platform = sp;
    if (write_user(pml4, sp, "x86_64", 7))
        return -1;
    sp &= ~0xFUL;
    sp -= 16;
    uint64_t random = sp;
    uint64_t seed[2];
    uint32_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    seed[0] = ((uint64_t)hi << 32 | lo) * 0x9E3779B97F4A7C15ULL;
    seed[1] = seed[0] ^ (uint64_t)uptime_ms() * 0xBF58476D1CE4E5B9ULL ^ (uint64_t)argc;
    if (write_user(pml4, sp, seed, 16))
        return -1;
    uint64_t vec[1 + MAX_ARGS + 1 + 8 + 1 + 32];
    int n = 0;
    vec[n++] = (uint64_t)argc;
    for (int i = 0; i < argc; i++)
        vec[n++] = argp[i];
    vec[n++] = 0;
    for (int i = 0; i < envc; i++)
        vec[n++] = envp[i];
    vec[n++] = 0;
    uint64_t aux[][2] = {
        { 3, e->phdr }, { 4, 56 }, { 5, (uint64_t)e->phnum }, { 6, PAGE_SIZE }, { 7, 0 }, { 8, 0 },
        { 9, e->entry }, { 11, uid }, { 12, uid }, { 13, uid }, { 14, uid }, { 15, platform }, { 17, 100 },
        { 23, 0 }, { 25, random }, { 0, 0 },
    };
    for (unsigned i = 0; i < sizeof aux / sizeof *aux; i++) {
        vec[n++] = aux[i][0];
        vec[n++] = aux[i][1];
    }
    sp -= (uint64_t)n * 8;
    sp &= ~0xFUL;
    if (write_user(pml4, sp, vec, (uint64_t)n * 8))
        return -1;
    *rsp = sp;
    *argv_out = sp + 8;
    return 0;
}

static int load_image(const char *path, int argc, const char *const *argv, struct image *img) {
    if (argc > MAX_ARGS)
        return -EINVAL;
    struct dirent st;
    if (vfs_stat(path, &st) || st.type != DT_FILE || st.size == 0)
        return -ENOENT;
    struct process *cur = process_current();
    if (cur && cur->uid != UID_ROOT && vfs_access(path, cur->uid, 1))
        return -EACCES;
    img->owner = (st.mode & 04000) ? (int64_t)st.uid : -1;
    struct file *f = vfs_open(path, O_READ);
    uint8_t *data = kmalloc(st.size);
    int r = 0;
    if (!f || !data || vfs_read(f, data, st.size) != (int64_t)st.size)
        r = -EIO;
    vfs_close(f);
    if (r == 0 && !(img->pml4 = vmm_new_space()))
        r = -ENOMEM;
    struct elf_info e;
    if (r == 0 && elf_load(img->pml4, data, st.size, &e)) {
        vmm_free_space(img->pml4);
        r = -ENOEXEC;
    }
    if (r == 0) {
        img->entry = e.entry;
        img->top = e.top;
        img->linux_abi = !e.native;
        int bad = img->linux_abi
                ? setup_linux_stack(img->pml4, argc, argv, &e, cur ? cur->uid : 0, &img->rsp, &img->argv)
                : setup_stack(img->pml4, argc, argv, &img->rsp, &img->argv);
        if (bad) {
            vmm_free_space(img->pml4);
            r = -ENOEXEC;
        }
    }
    kfree(data);
    return r;
}

static void set_name(struct process *p, const char *path) {
    const char *base = path;
    for (const char *c = path; *c; c++)
        if (*c == '/')
            base = c + 1;
    memset(p->name, 0, sizeof p->name);
    strncpy(p->name, base, sizeof p->name - 1);
}

static void link_process(struct process *p, thread_fn fn) {
    uint64_t flags = irq_save();
    p->pid = next_pid++;
    if (!p->pgid)
        p->pgid = p->sid = p->pid;
    p->next = procs;
    procs = p;
    p->next_tid = 2;
    p->thread = thread_create_ex(p->name, fn, p, p);
    p->thread->priority = p->priority;
    p->thread->tid = 1;
    irq_restore(flags);
}

struct uthread_start {
    uint64_t entry, rsp, arg0, arg1;
};

static void uthread_start(void *arg) {
    struct uthread_start s = *(struct uthread_start *)arg;
    kfree(arg);
    enter_user(s.entry, s.rsp, s.arg0, s.arg1);
}

int process_thread_create(uint64_t entry, uint64_t stack_top, uint64_t arg0, uint64_t arg1) {
    struct process *p = process_current();
    if (!p || entry >= USER_TOP || stack_top >= USER_TOP || stack_top < 4096)
        return -EINVAL;
    struct uthread_start *s = kmalloc(sizeof *s);
    if (!s)
        return -ENOMEM;
    s->entry = entry;
    s->rsp = (stack_top & ~0xFUL) - 8;
    s->arg0 = arg0;
    s->arg1 = arg1;
    uint64_t flags = irq_save();
    int slot = -1;
    for (int i = 0; i < MAX_UTHREADS; i++)
        if (!p->uthreads[i].thread || p->uthreads[i].done == 2)
            slot = slot < 0 ? i : slot;
    if (slot < 0) {
        irq_restore(flags);
        kfree(s);
        return -ENOMEM;
    }
    struct uthread *u = &p->uthreads[slot];
    u->tid = p->next_tid++;
    u->done = 0;
    u->code = 0;
    u->thread = thread_create_ex(p->name, uthread_start, s, p);
    u->thread->priority = p->priority;
    u->thread->tid = u->tid;
    irq_restore(flags);
    return u->tid;
}

static struct uthread *find_uthread(struct process *p, struct thread *t) {
    for (int i = 0; i < MAX_UTHREADS; i++)
        if (p->uthreads[i].thread == t && p->uthreads[i].done == 0)
            return &p->uthreads[i];
    return 0;
}

int process_threads(struct process *p) {
    int n = p->exited ? 0 : 1;
    for (int i = 0; i < MAX_UTHREADS; i++)
        n += p->uthreads[i].thread && p->uthreads[i].done == 0;
    return n;
}

void process_thread_exit(int code) {
    struct process *p = process_current();
    struct uthread *u = p ? find_uthread(p, thread_current()) : 0;
    if (!u)
        process_exit(code);
    umutex_release_thread(thread_current());
    cli();
    u->code = code;
    u->done = 1;
    thread_current()->proc = 0;
    vmm_switch(vmm_kernel_pml4());
    thread_exit();
}

int process_thread_join(int tid) {
    struct process *p = process_current();
    for (;;) {
        struct uthread *u = 0;
        for (int i = 0; i < MAX_UTHREADS; i++)
            if (p->uthreads[i].thread && p->uthreads[i].tid == tid && p->uthreads[i].done != 2)
                u = &p->uthreads[i];
        if (!u || tid == thread_current()->tid)
            return -ESRCH;
        if (u->done == 1) {
            u->done = 2;
            return u->code;
        }
        if (p->killed)
            return -EINTR;
        sleep(1);
    }
}

int process_spawn(const char *path, int argc, const char *const *argv) {
    return process_spawn_as(path, argc, argv, -1, 0);
}

int process_spawn_as(const char *path, int argc, const char *const *argv, int uid, const char *cwd) {
    struct image img;
    int r = load_image(path, argc, argv, &img);
    if (r)
        return r;
    struct process *p = kzalloc(sizeof *p);
    if (!p) {
        vmm_free_space(img.pml4);
        return -ENOMEM;
    }
    struct process *parent = uid < 0 ? process_current() : 0;
    set_name(p, path);
    p->pml4 = img.pml4;
    p->heap_start = p->brk = (img.top + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    p->ppid = parent ? parent->pid : 0;
    p->uid = uid >= 0 ? (uint32_t)uid : parent ? parent->uid : UID_ROOT;
    p->ruid = uid >= 0 ? (uint32_t)uid : parent ? parent->ruid : UID_ROOT;
    if (img.owner >= 0)
        p->uid = (uint32_t)img.owner;
    p->priority = parent ? parent->priority : 3;
    strcpy(p->cwd, cwd ? cwd : parent ? parent->cwd : "/");
    p->entry = img.entry;
    p->user_rsp = img.rsp;
    p->argc = argc;
    p->argv = img.argv;
    p->linux_abi = img.linux_abi;
    sem_init(&p->child_exit, 0);
    if (parent) {
        for (int i = 0; i < 3; i++)
            p->fds[i] = vfs_dup(parent->fds[i]);
    } else {
        struct file *con = vfs_open("/dev/console", O_READ);
        p->fds[0] = con;
        p->fds[1] = vfs_dup(con);
        p->fds[2] = vfs_dup(con);
    }
    if (parent) {
        p->pgid = parent->pgid;
        p->sid = parent->sid;
    }
    link_process(p, user_start);
    return p->pid;
}

int process_execve(struct syscall_frame *f, const char *path, int argc, const char *const *argv) {
    struct process *p = process_current();
    struct image img;
    int r = load_image(path, argc, argv, &img);
    if (r)
        return r;
    uint64_t *old = p->pml4;
    uint64_t flags = irq_save();
    p->pml4 = img.pml4;
    vmm_switch(p->pml4);
    irq_restore(flags);
    vmm_free_space(old);
    p->nvmas = 0;
    p->linux_abi = img.linux_abi;
    thread_set_fs(thread_current(), 0);
    signal_exec(p);
    if (img.owner >= 0)
        p->uid = (uint32_t)img.owner;
    set_name(p, path);
    memcpy(thread_current()->name, p->name, sizeof p->name);
    p->heap_start = p->brk = (img.top + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    memset(f, 0, sizeof *f);
    f->rcx = img.entry;
    f->r11 = 0x202;
    f->rsp = img.rsp;
    f->rdi = argc;
    f->rsi = img.argv;
    return 0;
}

extern void fork_return(struct syscall_frame *f) __attribute__((noreturn));

static void fork_start(void *arg) {
    struct process *p = arg;
    struct syscall_frame f = *p->fork_frame;
    kfree(p->fork_frame);
    p->fork_frame = 0;
    f.rax = 0;
    fork_return(&f);
}

int process_fork(struct syscall_frame *f) {
    struct process *parent = process_current();
    struct process *p = kzalloc(sizeof *p);
    if (!p)
        return -ENOMEM;
    p->fork_frame = kmalloc(sizeof *f);
    p->pml4 = p->fork_frame ? vmm_clone_space(parent->pml4) : 0;
    if (!p->pml4) {
        kfree(p->fork_frame);
        kfree(p);
        return -ENOMEM;
    }
    *p->fork_frame = *f;
    mm_fork(parent, p);
    signal_fork(parent, p);
    strcpy(p->name, parent->name);
    strcpy(p->cwd, parent->cwd);
    p->heap_start = parent->heap_start;
    p->brk = parent->brk;
    p->ppid = parent->pid;
    p->uid = parent->uid;
    p->ruid = parent->ruid;
    p->priority = parent->priority;
    p->linux_abi = parent->linux_abi;
    for (int i = 0; i < MAX_FDS; i++)
        p->fds[i] = vfs_dup(parent->fds[i]);
    sem_init(&p->child_exit, 0);
    uint64_t flags = irq_save();
    link_process(p, fork_start);
    p->thread->fs_base = thread_current()->fs_base;
    fpu_save(p->thread->fpu);
    irq_restore(flags);
    return p->pid;
}

static void unlink_process(struct process *p) {
    struct process **pp = &procs;
    while (*pp != p)
        pp = &(*pp)->next;
    *pp = p->next;
}

static int wait_matches(struct process *me, struct process *p, int pid) {
    if (p->ppid != (me ? me->pid : 0))
        return 0;
    if (pid > 0)
        return p->pid == pid;
    if (pid == -1 || !me)
        return 1;
    return p->pgid == (pid == 0 ? me->pgid : -pid);
}

int process_wait(int pid, int *status, int options) {
    struct process *me = process_current();
    for (;;) {
        uint64_t flags = irq_save();
        int have_child = 0, id = 0;
        struct process *done = 0;
        for (struct process *p = procs; p; p = p->next) {
            if (!wait_matches(me, p, pid))
                continue;
            have_child = 1;
            if (p->exited) {
                done = p;
                break;
            }
            if ((options & WUNTRACED) && p->stop_report) {
                p->stop_report = 0;
                id = p->pid;
                if (status)
                    *status = WSTOP_MARK | p->stop_sig;
                break;
            }
            if ((options & WCONTINUED) && p->cont_report) {
                p->cont_report = 0;
                id = p->pid;
                if (status)
                    *status = WCONT_MARK;
                break;
            }
        }
        if (done)
            unlink_process(done);
        irq_restore(flags);
        if (id)
            return id;
        if (done) {
            id = done->pid;
            if (status)
                *status = done->exit_code;
            kfree(done);
            return id;
        }
        if (!have_child)
            return -ECHILD;
        if (options & WNOHANG)
            return 0;
        if (me)
            sem_wait(&me->child_exit);
        else
            sleep(10);
    }
}

int process_group_exists(int pgid, int sid, int live) {
    for (struct process *p = procs; p; p = p->next)
        if (p->pgid == pgid && p->sid == sid && !(live && p->exited))
            return 1;
    return 0;
}

int process_setpgid(int pid, int pgid) {
    struct process *me = process_current();
    if (pgid < 0)
        return -EINVAL;
    uint64_t flags = irq_save();
    struct process *p = pid ? process_find(pid) : me;
    int r = 0;
    if (!p || p->exited || (p != me && p->ppid != me->pid))
        r = -ESRCH;
    else if (p->sid != me->sid || p->sid == p->pid)
        r = -EPERM;
    else {
        if (!pgid)
            pgid = p->pid;
        if (pgid != p->pid && !process_group_exists(pgid, me->sid, 0))
            r = -EPERM;
        else
            p->pgid = pgid;
    }
    irq_restore(flags);
    return r;
}

int process_getpgid(int pid) {
    struct process *p = pid ? process_find(pid) : process_current();
    return p && !p->exited ? p->pgid : -ESRCH;
}

int process_getsid(int pid) {
    struct process *p = pid ? process_find(pid) : process_current();
    return p && !p->exited ? p->sid : -ESRCH;
}

int process_setsid(void) {
    struct process *me = process_current();
    uint64_t flags = irq_save();
    int r = -EPERM;
    if (me->pgid != me->pid && !process_group_exists(me->pid, me->sid, 0)) {
        me->pgid = me->sid = me->pid;
        r = me->pid;
    }
    irq_restore(flags);
    return r;
}

void process_exit(int code) {
    struct process *p = process_current();
    if (!p)
        thread_exit();
    if (thread_current() != p->thread) {
        if (!p->killed) {
            p->kill_code = code;
            p->killed = 1;
            if (p->thread)
                thread_wake(p->thread);
        }
        process_thread_exit(code);
    }
    if (p->kill_code && code == -9)
        code = p->kill_code;
    for (int i = 0; i < MAX_UTHREADS; i++) {
        struct uthread *u = &p->uthreads[i];
        if (u->thread && u->done == 0) {
            p->killed = 1;
            thread_wake(u->thread);
        }
    }
    for (;;) {
        int running = 0;
        for (int i = 0; i < MAX_UTHREADS; i++)
            running += p->uthreads[i].thread && p->uthreads[i].done == 0;
        if (!running)
            break;
        sleep(1);
    }
    umutex_release_thread(thread_current());
    for (int i = 0; i < MAX_FDS; i++) {
        vfs_close(p->fds[i]);
        p->fds[i] = 0;
    }
    wm_destroy_owner(p->pid);
    tty_session_exit(p);
    sched_account_exit(thread_current());
    cli();
    p->cpu_ms = thread_current()->ticks * 1000 / PIT_HZ;
    for (struct process *c = procs; c; c = c->next)
        if (c->ppid == p->pid)
            c->ppid = 1;
    struct process *init = process_find(1);
    if (init && init != p && process_find(p->ppid) == 0)
        p->ppid = 1;
    struct process *notify = process_find(p->ppid);
    if (notify && notify != p)
        signal_send(notify, SIGCHLD);
    thread_current()->proc = 0;
    vmm_switch(vmm_kernel_pml4());
    vmm_free_space(p->pml4);
    p->pml4 = 0;
    p->exit_code = code;
    p->exited = 1;
    p->thread = 0;
    struct process *parent = process_find(p->ppid);
    if (parent)
        sem_post(&parent->child_exit);
    if (init && init != parent)
        sem_post(&init->child_exit);
    thread_exit();
}

int process_list(struct proc_info *out, int max) {
    uint64_t flags = irq_save();
    int n = 0;
    for (struct process *p = procs; p && n < max; p = p->next) {
        memset(&out[n], 0, sizeof out[n]);
        out[n].pid = p->pid;
        out[n].ppid = p->ppid;
        out[n].pgid = p->pgid;
        out[n].sid = p->sid;
        strncpy(out[n].name, p->name, sizeof out[n].name - 1);
        out[n].uid = p->uid;
        out[n].priority = p->priority;
        if (p->exited || !p->thread) {
            out[n].state = PROC_TERMINATED;
            out[n].cpu_ms = p->cpu_ms;
        } else {
            out[n].state = p->stopped ? PROC_STOPPED : (int)p->thread->state;
            out[n].cpu_ms = p->thread->ticks * 1000 / PIT_HZ;
            out[n].mem_kb = vmm_user_pages(p->pml4) * PAGE_SIZE / 1024;
            out[n].threads = process_threads(p);
        }
        n++;
    }
    irq_restore(flags);
    return n;
}

int process_count(void) {
    uint64_t flags = irq_save();
    int n = 0;
    for (struct process *p = procs; p; p = p->next)
        if (!p->exited)
            n++;
    irq_restore(flags);
    return n;
}

int process_kill(int pid, uint32_t uid) {
    return signal_kill(pid, SIGKILL, uid);
}

int process_set_priority(int pid, int priority, uint32_t uid) {
    if (priority < 0 || priority >= PRIORITY_LEVELS)
        return -EINVAL;
    uint64_t flags = irq_save();
    struct process *p = process_find(pid);
    int r = -ESRCH;
    if (p && !p->exited) {
        if (uid != UID_ROOT && (p->uid != uid || priority < p->priority)) {
            r = -EPERM;
        } else {
            p->priority = priority;
            if (p->thread)
                p->thread->priority = priority;
            r = 0;
        }
    }
    irq_restore(flags);
    return r;
}
