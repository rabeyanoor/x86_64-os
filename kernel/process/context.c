#include <process/scheduler.h>
#include <process/process.h>
#include <arch/gdt.h>
#include <arch/cpu.h>
#include <kernel/syscall.h>
#include <mm/vmm.h>

extern void switch_context(uint64_t *old_rsp, uint64_t new_rsp);
extern void thread_trampoline(void);

static void wrmsr_fs(uint64_t v) {
    asm volatile ("wrmsr" : : "c"(0xC0000100u), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

void thread_set_fs(struct thread *t, uint64_t base) {
    t->fs_base = base;
    if (t == thread_current())
        wrmsr_fs(base);
}

void context_init(struct thread *t, thread_fn fn, void *arg) {
    uint64_t *sp = (uint64_t *)t->stack_top;
    *--sp = (uint64_t)thread_trampoline;
    *--sp = 0;
    *--sp = 0;
    *--sp = (uint64_t)fn;
    *--sp = (uint64_t)arg;
    *--sp = 0;
    *--sp = 0;
    t->rsp = (uint64_t)sp;
}

void context_switch(struct thread *prev, struct thread *next) {
    if (next->stack_top) {
        tss_set_kernel_stack(next->stack_top);
        syscall_set_kernel_stack(next->stack_top);
    }
    vmm_switch(next->proc ? next->proc->pml4 : vmm_kernel_pml4());
    if (prev->fs_base != next->fs_base)
        wrmsr_fs(next->fs_base);
    fpu_save(prev->fpu);
    fpu_restore(next->fpu);
    switch_context(&prev->rsp, next->rsp);
}
