#include <process/scheduler.h>
#include <process/process.h>
#include <arch/gdt.h>
#include <arch/cpu.h>
#include <kernel/syscall.h>
#include <mm/vmm.h>

extern void switch_context(uint64_t *old_rsp, uint64_t new_rsp);
extern void thread_trampoline(void);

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
    fpu_save(prev->fpu);
    fpu_restore(next->fpu);
    switch_context(&prev->rsp, next->rsp);
}
