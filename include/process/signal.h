#pragma once

#include <stdint.h>
#include <kernel/syscall.h>
#include <arch/idt.h>

struct process;

#define SIG_DFL_HANDLER 0
#define SIG_IGN_HANDLER 1

int signal_send(struct process *p, int sig);
int signal_kill(int pid, int sig, uint32_t uid);
int signal_group(int pgid, int sig, uint32_t uid);
int signal_ignored(struct process *p, int sig);
void signal_check_stop(void);
int signal_for_exception(uint64_t vector);
int signal_catches(struct process *p, int sig);
void signal_deliver_syscall(struct syscall_frame *f);
void signal_deliver_regs(struct regs *r);
__attribute__((noreturn)) void signal_return(struct syscall_frame *f);
int64_t signal_action(int sig, uint64_t handler, uint64_t restorer);
int64_t signal_mask(int how, uint32_t set);
void signal_fork(struct process *parent, struct process *child);
void signal_exec(struct process *p);
