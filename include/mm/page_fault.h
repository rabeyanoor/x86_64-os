#pragma once

#include <stdint.h>
#include <arch/idt.h>

struct process;

int page_fault_handle(struct regs *r, uint64_t addr);
int page_fault_populate(struct process *p, uint64_t addr);
uint64_t page_faults_handled(void);
int page_fault_cow(struct process *p, uint64_t addr);
uint64_t page_fault_cow_copies(void);
