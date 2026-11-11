#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <kernel/boot_info.h>
#include <arch/io.h>
#include <drivers/serial.h>
#include <drivers/framebuffer.h>
#include <gui/console.h>
#include <kernel/printk.h>
#include <arch/cpu.h>
#include <drivers/pci.h>
#include <drivers/virtio_blk.h>
#include <fs/fat32.h>
#include <net/net.h>
#include <arch/gdt.h>
#include <arch/idt.h>
#include <arch/pic.h>
#include <arch/lapic.h>
#include <drivers/timer.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <mm/heap.h>
#include <drivers/ps2.h>
#include <drivers/input.h>
#include <gui/cursor.h>
#include <process/scheduler.h>
#include <sync/sync.h>
#include <process/process.h>
#include <kernel/syscall.h>
#include <drivers/tty.h>
#include <fs/vfs.h>
#include <gui/window_manager.h>
#include <gui/terminal.h>
#include <gui/apps.h>
#include <arch/power.h>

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
    if (boot_info_collect())
        halt_forever();
    const struct boot_info *bi = boot_info();
    struct limine_framebuffer *lfb = bi->framebuffer;
    if (lfb->memory_model != LIMINE_FRAMEBUFFER_RGB || lfb->bpp != 32)
        halt_forever();

    serial_init();
    fb_init(lfb);
    console_init(fb_rgb(230, 230, 230), fb_rgb(0x1E, 0x3A, 0x5F));
    kprintf("=================================\n");
    kprintf("             MiniOS\n");
    kprintf("=================================\n\n");
    kprintf("Bootloader: Limine %s (%s)\n", bi->loader_version, bi->uefi ? "UEFI" : "BIOS");
    kprintf("Architecture: x86_64\n");
    kprintf("Kernel: MiniOS %s\n\n", KERNEL_VERSION);
    kprintf("[OK] Framebuffer %lux%lu\n", fb.width, fb.height);
    kprintf("[OK] Serial port COM1\n");

    gdt_init();
    kprintf("[OK] GDT and TSS loaded\n");
    idt_init();
    kprintf("[OK] IDT with 256 vectors\n");
    pic_init();
    sti();
    kprintf("[OK] Interrupt system ready\n");

    pmm_init(bi->memmap, bi->hhdm_offset);
    vmm_init();
    heap_init();
    heap_selftest();

    lapic_init();
    pit_init();
    kprintf("[OK] Timer initialized (%d Hz)\n", PIT_HZ);

    keyboard_init();
    mouse_init();
    kprintf("[OK] PS/2 keyboard and mouse\n");

    cpu_init();
    sched_init();
    thread_create("kworker1", worker, (void *)1);
    thread_create("kworker2", worker, (void *)2);

    pci_scan();
    blk_init();
    net_init();
    tty_init();
    syscall_init();
    vfs_init(bi->initrd, bi->initrd_size);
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

    kprintf("[OK] Kernel initialized\n\n");
    const char *init_argv[] = { "init" };
    if (process_spawn("/bin/init", 1, init_argv) < 0)
        panic("could not start /bin/init");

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
        input_wait();
    }
}
