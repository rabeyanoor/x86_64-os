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
#include <arch/x86_64/lapic.h>
#include <drivers/pit.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <drivers/ps2.h>
#include <drivers/input.h>
#include <gui/cursor.h>
#include <proc/sched.h>
#include <proc/sync.h>
#include <proc/process.h>
#include <arch/x86_64/syscall.h>
#include <drivers/tty.h>
#include <fs/vfs.h>

__attribute__((used, section(".limine_requests")))
static volatile uint64_t limine_base_revision[] = LIMINE_BASE_REVISION(6);

__attribute__((used, section(".limine_requests")))
static volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests")))
static volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST_ID,
    .revision = 0
};

__attribute__((used, section(".limine_requests_start")))
static volatile uint64_t limine_requests_start_marker[] = LIMINE_REQUESTS_START_MARKER;

__attribute__((used, section(".limine_requests_end")))
static volatile uint64_t limine_requests_end_marker[] = LIMINE_REQUESTS_END_MARKER;

static volatile uint64_t worker_count[3];

static void draw_status(void) {
    char text[96];
    int len = ksnprintf(text, sizeof text, " x86_64-os   uptime %lu s   thread 1: %lu   thread 2: %lu ",
                        uptime_ms() / 1000, worker_count[1], worker_count[2]);
    uint32_t fg = fb_rgb(0x1E, 0x3A, 0x5F), bg = fb_rgb(255, 220, 120);
    uint64_t flags = irq_save();
    cursor_hide();
    fb_fill_rect(0, 0, fb.width, FONT_H, bg);
    for (int i = 0; i < len; i++)
        console_draw_char(i * FONT_W, 0, text[i], fg, bg);
    cursor_show();
    irq_restore(flags);
}

static mutex_t counter_lock;

static void worker(void *arg) {
    uint64_t n = (uint64_t)arg;
    for (;;) {
        mutex_lock(&counter_lock);
        worker_count[n]++;
        mutex_unlock(&counter_lock);
        sleep(n == 1 ? 100 : 250);
    }
}

static void clock_thread(void *arg) {
    (void)arg;
    for (;;) {
        draw_status();
        sleep(250);
    }
}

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

    if (!memmap_request.response || !hhdm_request.response)
        panic("no memory map from the bootloader");
    pmm_init(memmap_request.response, hhdm_request.response->offset);
    vmm_init();
    heap_init();
    heap_selftest();

    lapic_init();
    pit_init();
    kprintf("timer: PIT at %d Hz\n", PIT_HZ);

    keyboard_init();
    mouse_init();
    cursor_init(fb.width / 2, fb.height / 2);
    kprintf("input: PS/2 keyboard and mouse ready\n");

    sched_init();
    thread_create("clock", clock_thread, 0);
    thread_create("worker1", worker, (void *)1);
    thread_create("worker2", worker, (void *)2);

    tty_init();
    syscall_init();
    if (module_request.response && module_request.response->module_count > 0) {
        struct limine_file *m = module_request.response->modules[0];
        vfs_init(m->address, m->size);
    } else {
        vfs_init(0, 0);
    }
    const char *sh_argv[] = { "sh" };
    if (process_spawn("/bin/sh", 1, sh_argv) < 0)
        kprintf("could not start /bin/sh\n");
    for (;;) {
        struct input_event ev;
        while (input_pop(&ev)) {
            if (ev.type == INPUT_MOUSE) {
                cursor_move(ev.dx, ev.dy);
            } else if (ev.pressed) {
                if (ev.key == KEY_F1) {
                    kprintf("\nWriting to an unmapped address...\n");
                    *(volatile uint64_t *)0x0000700000000000ULL = 1;
                }
                if (ev.key < 0x80)
                    tty_input((char)ev.key);
            }
        }
        yield();
        hlt();
    }
}
