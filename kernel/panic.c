#include <stdint.h>
#include <kernel/printk.h>
#include <gui/console.h>
#include <arch/io.h>

uint64_t __stack_chk_guard = 0x595e9fbd94fda766ULL;

void panic(const char *fmt, ...) {
    cli();
    console_hook = 0;
    console_quiet = 0;
    kprintf("\n[KERNEL PANIC] ");
    va_list ap;
    va_start(ap, fmt);
    kvprintf(fmt, ap);
    va_end(ap);
    kprintf("\nx86_64-os stopped safely.\n");
    halt_forever();
}

__attribute__((noreturn)) void __stack_chk_fail(void) {
    panic("kernel stack smashing detected");
}
