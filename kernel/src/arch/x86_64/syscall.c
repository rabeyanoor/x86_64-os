#include <arch/x86_64/syscall.h>
#include <arch/x86_64/gdt.h>
#include <proc/process.h>
#include <proc/sched.h>
#include <fs/vfs.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <drivers/pit.h>
#include <lib/string.h>
#include <lib/kprintf.h>

enum {
    SYS_READ, SYS_WRITE, SYS_OPEN, SYS_CLOSE, SYS_EXIT, SYS_EXEC, SYS_WAIT,
    SYS_READDIR, SYS_SLEEP, SYS_GETPID, SYS_SBRK, SYS_UPTIME, SYS_MEMINFO,
};

#define MSR_EFER   0xC0000080
#define MSR_STAR   0xC0000081
#define MSR_LSTAR  0xC0000082
#define MSR_FMASK  0xC0000084

#define PATH_MAX 128
#define MAX_ARGS 16

extern void syscall_entry(void);
extern uint64_t syscall_kernel_rsp;

static uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    asm volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static void wrmsr(uint32_t msr, uint64_t v) {
    asm volatile ("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

void syscall_init(void) {
    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | 1);
    wrmsr(MSR_STAR, ((uint64_t)GDT_KERNEL_DATA << 48) | ((uint64_t)GDT_KERNEL_CODE << 32));
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);
    wrmsr(MSR_FMASK, 0x700);
    kprintf("syscall: ready\n");
}

void syscall_set_kernel_stack(uint64_t rsp) {
    syscall_kernel_rsp = rsp;
}

static int user_range(uint64_t addr, uint64_t len) {
    struct process *p = process_current();
    if (!p || addr == 0 || addr >= USER_TOP || len > USER_TOP - addr)
        return 0;
    for (uint64_t va = addr & ~0xFFFUL; va < addr + len; va += PAGE_SIZE)
        if (!vmm_translate(p->pml4, va))
            return 0;
    return 1;
}

static int user_string(uint64_t addr, char *out, uint64_t max) {
    for (uint64_t i = 0; i < max; i++) {
        if (!user_range(addr + i, 1))
            return -1;
        out[i] = *(const char *)(addr + i);
        if (!out[i])
            return 0;
    }
    return -1;
}

static struct file *get_fd(int64_t fd) {
    struct process *p = process_current();
    if (fd < 0 || fd >= MAX_FDS)
        return 0;
    return p->fds[fd];
}

static int64_t sys_exec(uint64_t upath, uint64_t uargv) {
    char path[PATH_MAX];
    if (user_string(upath, path, sizeof path))
        return -1;
    char *args[MAX_ARGS];
    int argc = 0;
    int64_t result = -1;
    while (uargv && argc < MAX_ARGS) {
        if (!user_range(uargv + argc * 8, 8))
            goto out;
        uint64_t s = *(uint64_t *)(uargv + argc * 8);
        if (!s)
            break;
        args[argc] = kmalloc(PATH_MAX);
        if (!args[argc] || user_string(s, args[argc], PATH_MAX)) {
            kfree(args[argc]);
            goto out;
        }
        argc++;
    }
    result = process_spawn(path, argc, (const char *const *)args);
out:
    for (int i = 0; i < argc; i++)
        kfree(args[i]);
    return result;
}

static int64_t sys_sbrk(int64_t inc) {
    struct process *p = process_current();
    uint64_t old = p->brk;
    if (inc < 0 || inc > 64 * 1024 * 1024)
        return -1;
    uint64_t end = old + inc;
    for (uint64_t va = (old + 0xFFF) & ~0xFFFUL; va < end; va += PAGE_SIZE) {
        if (vmm_translate(p->pml4, va))
            continue;
        uint64_t phys = pmm_alloc();
        if (!phys || !vmm_map_in(p->pml4, va, phys, PTE_USER | PTE_WRITE | PTE_NX))
            return -1;
    }
    p->brk = end;
    return old;
}

void syscall_dispatch(struct syscall_frame *f) {
    struct process *p = process_current();
    int64_t r = -1;
    switch (f->rax) {
    case SYS_READ: {
        struct file *file = get_fd(f->rdi);
        if (file && user_range(f->rsi, f->rdx))
            r = vfs_read(file, (void *)f->rsi, f->rdx);
        break;
    }
    case SYS_WRITE: {
        struct file *file = get_fd(f->rdi);
        if (file && user_range(f->rsi, f->rdx))
            r = vfs_write(file, (const void *)f->rsi, f->rdx);
        break;
    }
    case SYS_OPEN: {
        char path[PATH_MAX];
        if (user_string(f->rdi, path, sizeof path))
            break;
        for (int fd = 0; fd < MAX_FDS; fd++) {
            if (!p->fds[fd]) {
                p->fds[fd] = vfs_open(path);
                r = p->fds[fd] ? fd : -1;
                break;
            }
        }
        break;
    }
    case SYS_CLOSE:
        if (get_fd(f->rdi)) {
            vfs_close(p->fds[f->rdi]);
            p->fds[f->rdi] = 0;
            r = 0;
        }
        break;
    case SYS_EXIT:
        process_exit((int)f->rdi);
    case SYS_EXEC:
        r = sys_exec(f->rdi, f->rsi);
        break;
    case SYS_WAIT:
        r = process_wait((int)f->rdi);
        break;
    case SYS_READDIR: {
        char path[PATH_MAX];
        if (user_string(f->rdi, path, sizeof path) || !user_range(f->rdx, sizeof(struct dirent)))
            break;
        r = vfs_readdir(path, f->rsi, (struct dirent *)f->rdx);
        break;
    }
    case SYS_SLEEP:
        sleep(f->rdi);
        r = 0;
        break;
    case SYS_GETPID:
        r = p->pid;
        break;
    case SYS_SBRK:
        r = sys_sbrk((int64_t)f->rdi);
        break;
    case SYS_UPTIME:
        r = uptime_ms();
        break;
    case SYS_MEMINFO:
        r = pmm_free_pages() * PAGE_SIZE / 1024;
        break;
    }
    f->rax = r;
}
