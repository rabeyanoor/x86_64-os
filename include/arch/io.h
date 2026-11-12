#pragma once

#include <stdint.h>

static inline void outb(uint16_t port, uint8_t val) {
    asm volatile ("outb %0, %1" : : "a"(val), "Nd"(port) : "memory");
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    asm volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port) : "memory");
    return ret;
}

static inline void outw(uint16_t port, uint16_t val) {
    asm volatile ("outw %0, %1" : : "a"(val), "Nd"(port) : "memory");
}

static inline uint16_t inw(uint16_t port) {
    uint16_t ret;
    asm volatile ("inw %1, %0" : "=a"(ret) : "Nd"(port) : "memory");
    return ret;
}

static inline void outl(uint16_t port, uint32_t val) {
    asm volatile ("outl %0, %1" : : "a"(val), "Nd"(port) : "memory");
}

static inline uint32_t inl(uint16_t port) {
    uint32_t ret;
    asm volatile ("inl %1, %0" : "=a"(ret) : "Nd"(port) : "memory");
    return ret;
}

static inline void io_wait(void) {
    outb(0x80, 0);
}

static inline void cli(void) { asm volatile ("cli" ::: "memory"); }
static inline void sti(void) { asm volatile ("sti" ::: "memory"); }
static inline void hlt(void) { asm volatile ("hlt" ::: "memory"); }

static inline uint64_t read_cr2(void) {
    uint64_t v;
    asm volatile ("mov %%cr2, %0" : "=r"(v));
    return v;
}

static inline uint64_t read_cr3(void) {
    uint64_t v;
    asm volatile ("mov %%cr3, %0" : "=r"(v));
    return v;
}

static inline void invlpg(uint64_t addr) {
    asm volatile ("invlpg (%0)" : : "r"(addr) : "memory");
}

static inline int interrupts_enabled(void) {
    uint64_t flags;
    asm volatile ("pushfq; pop %0" : "=r"(flags));
    return (flags >> 9) & 1;
}

static inline uint64_t irq_save(void) {
    uint64_t flags;
    asm volatile ("pushfq; pop %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void irq_restore(uint64_t flags) {
    if (flags & (1 << 9))
        sti();
}

__attribute__((noreturn)) static inline void halt_forever(void) {
    for (;;) {
        cli();
        hlt();
    }
}
