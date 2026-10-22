#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <boot/limine.h>
#include <arch/x86_64/io.h>
#include <drivers/serial.h>
#include <gui/fb.h>
#include <gui/console.h>
#include <lib/kprintf.h>
#include <arch/x86_64/gdt.h>
#include <arch/x86_64/idt.h>
#include <arch/x86_64/pic.h>

__attribute__((used, section(".limine_requests")))
static volatile uint64_t limine_base_revision[] = LIMINE_BASE_REVISION(6);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t limine_requests_start_marker[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t limine_requests_end_marker[] = LIMINE_REQUESTS_END_MARKER;

void kmain(void) {
    if (LIMINE_BASE_REVISION_SUPPORTED(limine_base_revision) == false)
        halt_forever();
    if (framebuffer_request.response == NULL
     || framebuffer_request.response->framebuffer_count < 1)
        halt_forever();
    struct limine_framebuffer *lfb = framebuffer_request.response->framebuffers[0];
    if (lfb->memory_model != LIMINE_FRAMEBUFFER_RGB || lfb->bpp != 32)
        halt_forever();

    serial_init();
    fb_init(lfb);
    console_init(fb_rgb(230, 230, 230), fb_rgb(0x1E, 0x3A, 0x5F));
    kprintf("Welcome to x86_64-os\n");
    kprintf("framebuffer %lux%lu, pitch %lu\n", fb.width, fb.height, fb.pitch);

    gdt_init();
    kprintf("gdt: loaded, tss ready\n");
    idt_init();
    kprintf("idt: 256 vectors\n");
    pic_init();
    sti();
    kprintf("interrupts: on, PIC at vectors 32-47\n");
    for (;;)
        hlt();
}
