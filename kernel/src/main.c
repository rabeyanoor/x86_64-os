#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <boot/limine.h>
#include <arch/x86_64/io.h>
#include <drivers/serial.h>
#include <gui/fb.h>
#include <gui/console.h>
#include <lib/kprintf.h>
#include <arch/x86_64/fpu.h>
#include <drivers/pci.h>
#include <drivers/blk.h>
#include <fs/fat32.h>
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
#include <gui/wm.h>
#include <gui/term.h>
#include <gui/apps.h>
#include <arch/x86_64/power.h>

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

static struct window *win_term, *win_files, *win_sysinfo, *win_taskmgr, *win_calc, *win_editor;

static void open_term(void) { wm_show(win_term); }
static void open_files(void) { wm_show(win_files); }
static void open_editor(void) { wm_show(win_editor); }
static void open_calc(void) { wm_show(win_calc); }
static void open_taskmgr(void) { wm_show(win_taskmgr); }
static void open_sysinfo(void) { wm_show(win_sysinfo); }
static void do_reboot(void) { power_reboot(); }
static void do_shutdown(void) { power_shutdown(); }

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
    kprintf("=================================\n");
    kprintf("            x86_64-os\n");
    kprintf("=================================\n\n");
    kprintf("Bootloader:   Limine\n");
    kprintf("Architecture: x86_64\n");
    kprintf("Kernel:       x86_64-os %s\n\n", KERNEL_VERSION);
    kprintf("[OK] Framebuffer %lux%lu\n", fb.width, fb.height);
    kprintf("[OK] Serial port COM1\n");

    gdt_init();
    kprintf("[OK] GDT and TSS loaded\n");
    idt_init();
    kprintf("[OK] IDT with 256 vectors\n");
    pic_init();
    sti();
    kprintf("[OK] Interrupt system ready\n");

    if (!memmap_request.response || !hhdm_request.response)
        panic("no memory map from the bootloader");
    pmm_init(memmap_request.response, hhdm_request.response->offset);
    vmm_init();
    heap_init();
    heap_selftest();

    lapic_init();
    pit_init();
    kprintf("[OK] Timer initialized (%d Hz)\n", PIT_HZ);

    keyboard_init();
    mouse_init();
    kprintf("[OK] PS/2 keyboard and mouse\n");

    fpu_init();
    sched_init();
    thread_create("worker1", worker, (void *)1);
    thread_create("worker2", worker, (void *)2);

    pci_scan();
    blk_init();
    tty_init();
    syscall_init();
    if (module_request.response && module_request.response->module_count > 0) {
        struct limine_file *m = module_request.response->modules[0];
        vfs_init(m->address, m->size);
    } else {
        vfs_init(0, 0);
    }
    vfs_mount_disk();

    wm_init();
    win_sysinfo = sysinfo_create(fb.width - 300, 40);
    win_files = files_create(fb.width - 330, 200);
    win_taskmgr = taskmgr_create(380, 120);
    win_calc = calc_create(700, 300);
    win_editor = editor_create(300, 160, fat_mounted() ? "/disk/notes.txt" : "/home/user/notes.txt");
    win_term = term_create(30, 30, 80, 26);
    wm_hide(win_taskmgr);
    wm_hide(win_calc);
    wm_hide(win_editor);
    wm_menu_add("Terminal", open_term);
    wm_menu_add("Files", open_files);
    wm_menu_add("Text Editor", open_editor);
    wm_menu_add("Calculator", open_calc);
    wm_menu_add("Task Manager", open_taskmgr);
    wm_menu_add("System Info", open_sysinfo);
    wm_menu_add("Reboot", do_reboot);
    wm_menu_add("Shut down", do_shutdown);
    kprintf("[OK] Window manager\n");
    console_hook = term_console_putc;
    wm_start();

    const char *sh_argv[] = { "sh" };
    if (process_spawn("/bin/sh", 1, sh_argv) < 0)
        kprintf("[FAIL] could not start /bin/sh\n");

    for (;;) {
        struct input_event ev;
        while (input_pop(&ev)) {
            if (ev.type == INPUT_MOUSE) {
                wm_mouse(ev.dx, ev.dy, ev.buttons);
            } else if (ev.pressed) {
                if (ev.key == KEY_F1) {
                    kprintf("\nWriting to an unmapped address...\n");
                    *(volatile uint64_t *)0x0000700000000000ULL = 1;
                } else {
                    wm_key(ev.key);
                }
            }
        }
        yield();
        hlt();
    }
}
