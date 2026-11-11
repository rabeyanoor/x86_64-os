#include <proc/process.h>
#include <proc/sched.h>
#include <proc/elf.h>
#include <arch/x86_64/syscall.h>
#include <arch/x86_64/io.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <lib/string.h>
#include <lib/kprintf.h>

#define STACK_TOP   0x00007FFFFFFFE000UL
#define STACK_PAGES 16
#define MAX_ARGS    16

static struct process *procs;
static int next_pid = 1;

struct process *process_current(void) {
    return thread_current()->proc;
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
    for (int i = 1; i <= STACK_PAGES; i++) {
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

int process_spawn(const char *path, int argc, const char *const *argv) {
    if (argc > MAX_ARGS)
        return -1;
    struct dirent st;
    if (vfs_stat(path, &st) || st.type != DT_FILE || st.size == 0)
        return -1;
    struct file *f = vfs_open(path, O_READ);
    uint8_t *image = kmalloc(st.size);
    if (!f || !image || vfs_read(f, image, st.size) != (int64_t)st.size) {
        vfs_close(f);
        kfree(image);
        return -1;
    }
    vfs_close(f);

    struct process *p = kzalloc(sizeof *p);
    p->pml4 = vmm_new_space();
    if (!p->pml4) {
        kfree(p);
        kfree(image);
        return -1;
    }
    uint64_t entry, top, rsp, uargv;
    int bad = elf_load(p->pml4, image, st.size, &entry, &top)
           || setup_stack(p->pml4, argc, argv, &rsp, &uargv);
    kfree(image);
    if (bad) {
        vmm_free_space(p->pml4);
        kfree(p);
        return -1;
    }

    const char *base = path;
    for (const char *c = path; *c; c++)
        if (*c == '/')
            base = c + 1;
    strncpy(p->name, base, sizeof p->name - 1);
    p->brk = top;
    p->entry = entry;
    p->user_rsp = rsp;
    p->argc = argc;
    p->argv = uargv;
    sem_init(&p->done, 0);
    struct file *con = vfs_open("/dev/console", O_READ);
    p->fds[0] = con;
    p->fds[1] = vfs_dup(con);
    p->fds[2] = vfs_dup(con);

    uint64_t flags = irq_save();
    p->pid = next_pid++;
    p->next = procs;
    procs = p;
    p->thread = thread_create_ex(p->name, user_start, p, p);
    irq_restore(flags);
    return p->pid;
}

int process_wait(int pid) {
    struct process *p = procs;
    while (p && p->pid != pid)
        p = p->next;
    if (!p)
        return -1;
    sem_wait(&p->done);
    int code = p->exit_code;

    uint64_t flags = irq_save();
    struct process **pp = &procs;
    while (*pp != p)
        pp = &(*pp)->next;
    *pp = p->next;
    irq_restore(flags);
    kfree(p);
    return code;
}

void process_exit(int code) {
    struct process *p = process_current();
    if (!p)
        thread_exit();
    for (int i = 0; i < MAX_FDS; i++) {
        vfs_close(p->fds[i]);
        p->fds[i] = 0;
    }
    cli();
    thread_current()->proc = 0;
    vmm_switch(vmm_kernel_pml4());
    vmm_free_space(p->pml4);
    p->pml4 = 0;
    p->exit_code = code;
    p->exited = 1;
    sem_post(&p->done);
    thread_exit();
}
