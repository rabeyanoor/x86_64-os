#pragma once

#include <stdint.h>

struct regs {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector, error;
    uint64_t rip, cs, rflags, rsp, ss;
};

typedef void (*irq_handler_t)(struct regs *r);

void idt_init(void);
int irq_register(uint8_t irq, irq_handler_t handler);
uint64_t irq_count(uint8_t irq);
