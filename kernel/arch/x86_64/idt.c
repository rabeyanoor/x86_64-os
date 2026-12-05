#include <process/signal.h>
#include <arch/idt.h>
#include <arch/gdt.h>
#include <arch/pic.h>
#include <arch/io.h>
#include <kernel/printk.h>
#include <gui/console.h>
#include <process/process.h>
#include <mm/page_fault.h>
#include <arch/smp.h>
#include <arch/lapic.h>
#include <drivers/timer.h>
#include <process/scheduler.h>

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct idt_entry idt[256];
#define IRQ_SHARED 4

static irq_handler_t irq_handlers[16][IRQ_SHARED];
extern const uint64_t isr_table[256];

static const char *exception_names[32] = {
    "Divide Error", "Debug", "Non-Maskable Interrupt", "Breakpoint",
    "Overflow", "Bound Range Exceeded", "Invalid Opcode", "Device Not Available",
    "Double Fault", "Coprocessor Segment Overrun", "Invalid TSS", "Segment Not Present",
    "Stack-Segment Fault", "General Protection Fault", "Page Fault", "Reserved",
    "x87 Floating-Point Exception", "Alignment Check", "Machine Check", "SIMD Floating-Point Exception",
    "Virtualization Exception", "Control Protection Exception", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved",
    "Hypervisor Injection Exception", "VMM Communication Exception", "Security Exception", "Reserved",
};

static void set_gate(int n, uint64_t handler, uint8_t ist, uint8_t type_attr) {
    idt[n].offset_low = handler & 0xFFFF;
    idt[n].selector = GDT_KERNEL_CODE;
    idt[n].ist = ist;
    idt[n].type_attr = type_attr;
    idt[n].offset_mid = (handler >> 16) & 0xFFFF;
    idt[n].offset_high = handler >> 32;
    idt[n].zero = 0;
}

void idt_init(void) {
    for (int i = 0; i < 256; i++)
        set_gate(i, isr_table[i], i == 8 ? 1 : 0, 0x8E);
    set_gate(0x80, isr_table[0x80], 0, 0xEE);
    idt_load();
}

void idt_load(void) {
    struct idt_ptr ptr = { sizeof idt - 1, (uint64_t)idt };
    asm volatile ("lidt %0" : : "m"(ptr));
}

int irq_register(uint8_t irq, irq_handler_t handler) {
    if (irq >= 16)
        return -1;
    for (int i = 0; i < IRQ_SHARED; i++) {
        if (!irq_handlers[irq][i] || irq_handlers[irq][i] == handler) {
            irq_handlers[irq][i] = handler;
            pic_unmask(irq);
            return 0;
        }
    }
    return -1;
}

static void exception(struct regs *r) {
    if (r->vector == 14 && page_fault_handle(r, read_cr2()))
        return;
    if ((r->cs & 3) && signal_catches(process_current(), signal_for_exception(r->vector))) {
        process_current()->sig_pending |= 1u << signal_for_exception(r->vector);
        signal_deliver_regs(r);
        return;
    }
    cli();
    if ((r->cs & 3) && process_current()) {
        kprintf("\n[%s] %s at rip %lx", process_current()->name, exception_names[r->vector], r->rip);
        if (r->vector == 14)
            kprintf(", address %lx", read_cr2());
        kprintf(": process killed\n");
        process_exit(-128 - (int)r->vector);
    }
    console_hook = 0;
    console_quiet = 0;
    kprintf("\n\n!!! CPU EXCEPTION %lu: %s (error code 0x%lx)\n",
            r->vector, exception_names[r->vector], r->error);
    if (r->vector == 14) {
        uint64_t cr2 = read_cr2();
        kprintf("[ERROR] Page fault detected\n");
        kprintf("CR2: 0x%016lx\n", cr2);
        kprintf("Error Code: 0x%08lx\n", r->error);
        kprintf("    page fault at 0x%016lx: %s, %s, %s mode\n", cr2,
                r->error & 1 ? "protection violation" : "page not present",
                r->error & 2 ? "write" : "read",
                r->error & 4 ? "user" : "kernel");
    }
    kprintf("    RIP=%016lx  CS=%04lx  RFLAGS=%016lx\n", r->rip, r->cs, r->rflags);
    kprintf("    RSP=%016lx  SS=%04lx\n", r->rsp, r->ss);
    kprintf("    RAX=%016lx  RBX=%016lx  RCX=%016lx\n", r->rax, r->rbx, r->rcx);
    kprintf("    RDX=%016lx  RSI=%016lx  RDI=%016lx\n", r->rdx, r->rsi, r->rdi);
    kprintf("    RBP=%016lx  R8 =%016lx  R9 =%016lx\n", r->rbp, r->r8, r->r9);
    kprintf("    R10=%016lx  R11=%016lx  R12=%016lx\n", r->r10, r->r11, r->r12);
    kprintf("    R13=%016lx  R14=%016lx  R15=%016lx\n", r->r13, r->r14, r->r15);
    kprintf("\n[KERNEL PANIC]\nx86_64-os stopped safely.\n");
    halt_forever();
}

static void user_checks(struct regs *r) {
    struct process *p = process_current();
    if (!(r->cs & 3) || !p)
        return;
    if (p->stopped)
        signal_check_stop();
    if (p->killed)
        process_exit(-9);
    signal_deliver_regs(r);
}

static int needs_attention(struct regs *r) {
    struct process *p = (r->cs & 3) ? process_current() : 0;
    return p && (p->stopped || p->killed || (p->sig_pending & ~p->sig_mask));
}

static void dispatch(struct regs *r) {
    if (r->vector < 32) {
        exception(r);
    } else if (r->vector == VECTOR_APIC_TIMER) {
        sched_tick_cpu(r);
        user_checks(r);
    } else if (r->vector == VECTOR_WAKE) {
        sched_wake_idle();
        user_checks(r);
    } else if (r->vector < 48) {
        uint8_t irq = r->vector - 32;
        if (pic_is_spurious(irq))
            return;
        pic_eoi(irq);
        for (int i = 0; i < IRQ_SHARED && irq_handlers[irq][i]; i++)
            irq_handlers[irq][i](r);
        user_checks(r);
    }
}

void interrupt_dispatch(struct regs *r) {
    if (r->vector == VECTOR_SPURIOUS)
        return;
    int timer = r->vector == 32 || r->vector == VECTOR_APIC_TIMER;
    if (r->vector == 32)
        pit_count();
    if (r->vector == VECTOR_APIC_TIMER || r->vector == VECTOR_WAKE)
        lapic_eoi();
    if (giant_held()) {
        dispatch(r);
        return;
    }
    if (timer && !needs_attention(r)) {
        if (!giant_trylock()) {
            if (r->vector == 32)
                pic_eoi(0);
            return;
        }
    } else {
        giant_lock();
    }
    dispatch(r);
    giant_unlock();
}
