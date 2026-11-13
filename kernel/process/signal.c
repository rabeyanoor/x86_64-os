#include <process/signal.h>
#include <process/process.h>
#include <process/scheduler.h>
#include <mm/vmm.h>
#include <arch/io.h>
#include <arch/cpu.h>
#include <lib/string.h>

_Static_assert(SYS_SIGRETURN == 69, "user/crt0.asm uses 69 for sigreturn");

#define UNBLOCKABLE ((1u << SIGKILL) | (1u << SIGSTOP))

struct sigframe {
    uint8_t fpu[512];
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t rip, rflags, rsp, mask, signo;
} __attribute__((aligned(16)));

extern void signal_iret(struct regs *r) __attribute__((noreturn));

#define STOP_SIGNALS ((1u << SIGSTOP) | (1u << SIGTSTP) | (1u << SIGTTIN) | (1u << SIGTTOU))

static int ignored_by_default(int sig) {
    return sig == SIGCHLD || sig == SIGCONT;
}

static int stops_by_default(int sig) {
    return (STOP_SIGNALS >> sig) & 1;
}

static void wake_all(struct process *p) {
    if (p->thread)
        thread_wake(p->thread);
    for (int i = 0; i < MAX_UTHREADS; i++)
        if (p->uthreads[i].thread && !p->uthreads[i].done)
            thread_wake(p->uthreads[i].thread);
}

static void notify_parent(struct process *p) {
    struct process *parent = process_find(p->ppid);
    if (!parent || parent == p || parent->exited)
        return;
    signal_send(parent, SIGCHLD);
    sem_post(&parent->child_exit);
}

int signal_ignored(struct process *p, int sig) {
    return p->sig_handler[sig] == SIG_IGN_HANDLER || (p->sig_mask & (1u << sig));
}

int signal_send(struct process *p, int sig) {
    if (sig <= 0 || sig >= NSIG)
        return -EINVAL;
    uint64_t flags = irq_save();
    if (p->exited) {
        irq_restore(flags);
        return -ESRCH;
    }
    if (sig == SIGCONT) {
        p->sig_pending &= ~STOP_SIGNALS;
        if (p->stopped) {
            p->stopped = 0;
            p->stop_report = 0;
            p->cont_report = 1;
            notify_parent(p);
        }
        wake_all(p);
    } else if (stops_by_default(sig)) {
        p->sig_pending &= ~(1u << SIGCONT);
    }
    uint64_t h = sig == SIGKILL || sig == SIGSTOP ? SIG_DFL_HANDLER : p->sig_handler[sig];
    if (h == SIG_IGN_HANDLER || (h == SIG_DFL_HANDLER && ignored_by_default(sig))) {
        irq_restore(flags);
        return 0;
    }
    if (h == SIG_DFL_HANDLER && stops_by_default(sig)) {
        if (!p->stopped && !p->killed) {
            p->stopped = 1;
            p->stop_sig = sig;
            p->stop_report = 1;
            p->cont_report = 0;
            notify_parent(p);
        }
        irq_restore(flags);
        return 0;
    }
    if (h == SIG_DFL_HANDLER) {
        if (!p->killed) {
            p->kill_code = -sig;
            p->killed = 1;
        }
    } else {
        p->sig_pending |= 1u << sig;
    }
    wake_all(p);
    irq_restore(flags);
    return 0;
}

void signal_check_stop(void) {
    struct process *p = process_current();
    while (p && p->stopped && !p->killed)
        sleep(20);
}

static int may_signal(struct process *p, uint32_t uid) {
    return uid == UID_ROOT || p->uid == uid;
}

int signal_group(int pgid, int sig, uint32_t uid) {
    if (sig < 0 || sig >= NSIG || pgid <= 0)
        return -EINVAL;
    uint64_t flags = irq_save();
    int found = 0, sent = 0;
    for (struct process *p = process_first(); p; p = p->next) {
        if (p->exited || p->pgid != pgid || p->pid == 1)
            continue;
        found = 1;
        if (!may_signal(p, uid))
            continue;
        sent = 1;
        if (sig)
            signal_send(p, sig);
    }
    irq_restore(flags);
    return sent ? 0 : found ? -EPERM : -ESRCH;
}

static int signal_all(int sig, uint32_t uid) {
    struct process *me = process_current();
    uint64_t flags = irq_save();
    int sent = 0;
    for (struct process *p = process_first(); p; p = p->next) {
        if (p->exited || p->pid == 1 || p == me || !may_signal(p, uid))
            continue;
        sent = 1;
        if (sig)
            signal_send(p, sig);
    }
    irq_restore(flags);
    return sent ? 0 : -ESRCH;
}

int signal_kill(int pid, int sig, uint32_t uid) {
    if (sig < 0 || sig >= NSIG)
        return -EINVAL;
    if (pid == -1)
        return signal_all(sig, uid);
    if (pid <= 0) {
        struct process *me = process_current();
        return signal_group(pid == 0 ? (me ? me->pgid : 0) : -pid, sig, uid);
    }
    uint64_t flags = irq_save();
    struct process *p = process_find(pid);
    int r = -ESRCH;
    if (p && !p->exited) {
        if (!may_signal(p, uid))
            r = -EPERM;
        else if (pid == 1)
            r = -EPERM;
        else
            r = sig ? signal_send(p, sig) : 0;
    }
    irq_restore(flags);
    return r;
}

int signal_for_exception(uint64_t vector) {
    switch (vector) {
    case 0: return SIGFPE;
    case 6: return SIGILL;
    case 13: return SIGSEGV;
    case 14: return SIGSEGV;
    case 16: return SIGFPE;
    case 19: return SIGFPE;
    default: return 0;
    }
}

int signal_catches(struct process *p, int sig) {
    return p && sig && p->sig_handler[sig] > SIG_IGN_HANDLER && !(p->sig_mask & (1u << sig));
}

static int next_signal(struct process *p) {
    uint32_t ready = p->sig_pending & ~p->sig_mask;
    if (!ready)
        return 0;
    int sig = __builtin_ctz(ready);
    p->sig_pending &= ~(1u << sig);
    return sig;
}

static int push_frame(struct process *p, int sig, struct sigframe *k, uint64_t *rsp) {
    k->signo = sig;
    k->mask = p->sig_mask;
    fpu_save(k->fpu);
    uint64_t sp = (k->rsp - 128 - sizeof *k) & ~15UL;
    uint64_t ret = sp - 8;
    if (k->rsp >= USER_TOP || sp < 4096 || copy_to_user(sp, k, sizeof *k) || copy_to_user(ret, &p->sig_restorer, 8))
        return -1;
    *rsp = ret;
    p->sig_mask |= 1u << sig;
    return 0;
}

void signal_deliver_syscall(struct syscall_frame *f) {
    struct process *p = process_current();
    int sig = p ? next_signal(p) : 0;
    if (!sig)
        return;
    struct sigframe k;
    k.r15 = f->r15; k.r14 = f->r14; k.r13 = f->r13; k.r12 = f->r12;
    k.r11 = f->r11; k.r10 = f->r10; k.r9 = f->r9; k.r8 = f->r8;
    k.rbp = f->rbp; k.rdi = f->rdi; k.rsi = f->rsi; k.rdx = f->rdx;
    k.rcx = f->rcx; k.rbx = f->rbx; k.rax = f->rax;
    k.rip = f->rcx; k.rflags = f->r11; k.rsp = f->rsp;
    uint64_t rsp;
    if (push_frame(p, sig, &k, &rsp))
        process_exit(-SIGSEGV);
    f->rcx = p->sig_handler[sig];
    f->r11 = (f->r11 & ~0x400UL) | 0x202;
    f->rsp = rsp;
    f->rdi = sig;
}

void signal_deliver_regs(struct regs *r) {
    struct process *p = process_current();
    int sig = p ? next_signal(p) : 0;
    if (!sig)
        return;
    struct sigframe k;
    k.r15 = r->r15; k.r14 = r->r14; k.r13 = r->r13; k.r12 = r->r12;
    k.r11 = r->r11; k.r10 = r->r10; k.r9 = r->r9; k.r8 = r->r8;
    k.rbp = r->rbp; k.rdi = r->rdi; k.rsi = r->rsi; k.rdx = r->rdx;
    k.rcx = r->rcx; k.rbx = r->rbx; k.rax = r->rax;
    k.rip = r->rip; k.rflags = r->rflags; k.rsp = r->rsp;
    uint64_t rsp;
    if (push_frame(p, sig, &k, &rsp))
        process_exit(-SIGSEGV);
    r->rip = p->sig_handler[sig];
    r->rflags = (r->rflags & ~0x400UL) | 0x202;
    r->rsp = rsp;
    r->rdi = sig;
}

void signal_return(struct syscall_frame *f) {
    struct process *p = process_current();
    struct sigframe k;
    if (copy_from_user(&k, f->rsp, sizeof k) || k.rip >= USER_TOP || k.rsp >= USER_TOP)
        process_exit(-SIGSEGV);
    p->sig_mask = (uint32_t)k.mask & ~UNBLOCKABLE;
    uint32_t mxcsr;
    memcpy(&mxcsr, k.fpu + 24, 4);
    mxcsr &= 0xFFFF;
    memcpy(k.fpu + 24, &mxcsr, 4);
    cli();
    fpu_restore(k.fpu);
    struct regs r;
    r.r15 = k.r15; r.r14 = k.r14; r.r13 = k.r13; r.r12 = k.r12;
    r.r11 = k.r11; r.r10 = k.r10; r.r9 = k.r9; r.r8 = k.r8;
    r.rbp = k.rbp; r.rdi = k.rdi; r.rsi = k.rsi; r.rdx = k.rdx;
    r.rcx = k.rcx; r.rbx = k.rbx; r.rax = k.rax;
    r.vector = r.error = 0;
    r.rip = k.rip;
    r.cs = 0x23;
    r.rflags = (k.rflags & 0xCD5) | 0x202;
    r.rsp = k.rsp;
    r.ss = 0x1B;
    signal_iret(&r);
}

int64_t signal_action(int sig, uint64_t handler, uint64_t restorer) {
    struct process *p = process_current();
    if (sig <= 0 || sig >= NSIG || sig == SIGKILL || sig == SIGSTOP)
        return -EINVAL;
    if (handler >= USER_TOP || restorer >= USER_TOP || (handler > SIG_IGN_HANDLER && !restorer))
        return -EFAULT;
    uint64_t flags = irq_save();
    uint64_t old = p->sig_handler[sig];
    p->sig_handler[sig] = handler;
    if (restorer)
        p->sig_restorer = restorer;
    if (handler <= SIG_IGN_HANDLER)
        p->sig_pending &= ~(1u << sig);
    irq_restore(flags);
    return old;
}

int64_t signal_mask(int how, uint32_t set) {
    struct process *p = process_current();
    uint32_t old = p->sig_mask;
    set &= ~UNBLOCKABLE & ~1u;
    if (how == SIG_BLOCK)
        p->sig_mask |= set;
    else if (how == SIG_UNBLOCK)
        p->sig_mask &= ~set;
    else if (how == SIG_SETMASK)
        p->sig_mask = set;
    else
        return -EINVAL;
    return old;
}

void signal_fork(struct process *parent, struct process *child) {
    child->pgid = parent->pgid;
    child->sid = parent->sid;
    memcpy(child->sig_handler, parent->sig_handler, sizeof child->sig_handler);
    child->sig_restorer = parent->sig_restorer;
    child->sig_mask = parent->sig_mask;
    child->sig_pending = 0;
}

void signal_exec(struct process *p) {
    for (int i = 0; i < NSIG; i++)
        if (p->sig_handler[i] != SIG_IGN_HANDLER)
            p->sig_handler[i] = SIG_DFL_HANDLER;
    p->sig_restorer = 0;
}
