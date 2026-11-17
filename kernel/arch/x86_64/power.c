#include <arch/power.h>
#include <arch/io.h>
#include <arch/acpi.h>
#include <kernel/printk.h>

void power_reboot(void) {
    kprintf("Rebooting...\n");
    cli();
    acpi_reset();
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++)
        ;
    outb(0x64, 0xFE);
    struct { uint16_t limit; uint64_t base; } __attribute__((packed)) none = { 0, 0 };
    asm volatile ("lidt %0; int3" : : "m"(none));
    halt_forever();
}

void power_shutdown(void) {
    kprintf("Shutting down...\n");
    cli();
    acpi_shutdown();
    outw(0x604, 0x2000);
    outw(0xB004, 0x2000);
    outw(0x4004, 0x3400);
    kprintf("It is now safe to turn off the computer.\n");
    halt_forever();
}
