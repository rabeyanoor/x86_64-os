#include <process/signal.h>
#include <kernel/syscall.h>
#include <arch/gdt.h>
#include <arch/smp.h>
#include <process/process.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <mm/page_fault.h>
#include <lib/string.h>
#include <kernel/printk.h>

#define MSR_EFER   0xC0000080
#define MSR_STAR   0xC0000081
#define MSR_LSTAR  0xC0000082
#define MSR_FMASK  0xC0000084

extern void syscall_entry(void);
static uint64_t calls;

static uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    asm volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static void wrmsr(uint32_t msr, uint64_t v) {
    asm volatile ("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

void syscall_cpu_init(void) {
    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | 1);
    wrmsr(MSR_STAR, ((uint64_t)GDT_KERNEL_DATA << 48) | ((uint64_t)GDT_KERNEL_CODE << 32));
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);
    wrmsr(MSR_FMASK, 0x700);
}

void syscall_init(void) {
    syscall_cpu_init();
    kprintf("[OK] System calls: %d calls via the syscall instruction\n", SYS_COUNT);
}

void syscall_set_kernel_stack(uint64_t rsp) {
    this_cpu()->kernel_rsp = rsp;
}

uint64_t syscall_count(void) {
    return calls;
}

int user_check(uint64_t addr, uint64_t len, int write) {
    struct process *p = process_current();
    if (!p || addr == 0 || addr >= USER_TOP || len > USER_TOP - addr)
        return 0;
    if (len == 0)
        return 1;
    for (uint64_t va = addr & ~0xFFFUL; va < addr + len; va += PAGE_SIZE) {
        if (vmm_user_access(p->pml4, va, write))
            continue;
        if (write && page_fault_cow(p, va) && vmm_user_access(p->pml4, va, write))
            continue;
        if (!page_fault_populate(p, va) || !vmm_user_access(p->pml4, va, write))
            return 0;
    }
    return 1;
}

int user_string(uint64_t addr, char *out, uint64_t max) {
    for (uint64_t i = 0; i < max; i++) {
        if (((addr + i) & 0xFFF) == 0 || i == 0)
            if (!user_check(addr + i, 1, 0))
                return -EFAULT;
        out[i] = *(const char *)(addr + i);
        if (!out[i])
            return 0;
    }
    return -EINVAL;
}

int copy_to_user(uint64_t dst, const void *src, uint64_t n) {
    if (!user_check(dst, n, 1))
        return -EFAULT;
    memcpy((void *)dst, src, n);
    return 0;
}

int copy_from_user(void *dst, uint64_t src, uint64_t n) {
    if (!user_check(src, n, 0))
        return -EFAULT;
    memcpy(dst, (const void *)src, n);
    return 0;
}

void syscall_dispatch(struct syscall_frame *f) {
    struct process *p = process_current();
    calls++;
    uint64_t n = f->rax;
    int64_t r = p->linux_abi ? linux_syscall(f) : n < SYS_COUNT && syscall_table[n] ? syscall_table[n](f) : -ENOSYS;
    f->rax = r;
    if (p->killed)
        process_exit(-9);
    signal_check_stop();
    if (p->killed)
        process_exit(-9);
    signal_deliver_syscall(f);
}
