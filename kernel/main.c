#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <kernel/boot_info.h>
#include <arch/io.h>
#include <drivers/serial.h>
#include <drivers/framebuffer.h>
#include <gui/console.h>
#include <kernel/printk.h>
#include <lib/string.h>
#include <arch/cpu.h>
#include <drivers/pci.h>
#include <drivers/virtio_blk.h>
#include <fs/fat32.h>
#include <net/net.h>
#include <drivers/usb.h>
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
#include <process/scheduler.h>
#include <sync/sync.h>
#include <process/process.h>
#include <kernel/syscall.h>
#include <drivers/tty.h>
#include <fs/vfs.h>
#include <gui/window_manager.h>
#include <gui/terminal.h>
#include <gui/apps.h>
#include <gui/launcher.h>
#include <gui/settings.h>
#include <gui/desktop.h>
#include <gui/session.h>
#include <mm/memtest.h>
#include <arch/power.h>
#include <arch/acpi.h>
#include <arch/smp.h>
#include <drivers/sound.h>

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

static void gui_init(void) {
    settings_load();
    settings_apply();
    wm_init();
    int cx = (int)fb.width / 2;
    struct window *hw = hardware_create(fb.width - 560, 60);
    struct window *files = files_create(fb.width - 720, 120);
    struct window *tasks = taskmgr_create(420, 120);
    struct window *prefs = settings_create(cx - 360, 60);
    struct window *store = software_create(cx - 430, 50);
    struct window *updates = updates_create(380, 160);
    struct window *rescue = recovery_create(360, 110);
    struct window *setup = installer_create(cx - 360, 80);
    struct window *perf = performance_create(cx - 320, 100);
    struct window *guard = security_create(cx - 320, 90);
    struct window *disks = disks_create(cx - 310, 80);
    struct window *about = about_create(cx - 220, 90);
    struct window *help = help_create(cx - 310, 120);
    struct window *viewer = viewer_create(cx - 380, 70);
    struct window *archive = archive_create(cx - 320, 110);
    struct window *term = term_create(200, 52, 96, 28);
    struct window *hidden[] = { hw, files, tasks, prefs, store, updates, rescue, setup, perf, guard, disks, about, help, viewer,
                               archive };
    for (unsigned i = 0; i < sizeof hidden / sizeof *hidden; i++)
        wm_hide(hidden[i]);
    wm_show(term);
    char installed[8];
    int live = !boot_option("installed", installed, sizeof installed);
    app_register_window("Terminal", "terminal", term, CAT_DEVELOPMENT, APP_DOCK | APP_DESKTOP);
    app_register_window("Files", "files", files, CAT_ACCESSORIES, APP_DOCK | APP_DESKTOP);
    app_register_program("Text Editor", "editor", "/bin/editor", CAT_ACCESSORIES, APP_DOCK | APP_DESKTOP);
    app_register_program("Calculator", "calculator", "/bin/calculator", CAT_ACCESSORIES, APP_DOCK | APP_DESKTOP);
    app_register_program("Monitor", "monitor", "/bin/monitor", CAT_SYSTEM, APP_DESKTOP);
    app_register_window("Task Manager", "taskmgr", tasks, CAT_SYSTEM, APP_DESKTOP);
    app_register_window("Settings", "settings", prefs, CAT_SETTINGS, APP_DOCK | APP_DESKTOP);
    app_register_window("Software", "software", store, CAT_SOFTWARE, APP_DOCK | APP_DESKTOP);
    app_register_window("Updates", "updates", updates, CAT_SOFTWARE, APP_DOCK);
    app_register_window("Performance", "performance", perf, CAT_SYSTEM, APP_DOCK);
    app_register_window("Security", "security", guard, CAT_SETTINGS, APP_DOCK);
    app_register_window("Disks", "disks", disks, CAT_SYSTEM, 0);
    app_register_window("Hardware", "hardware", hw, CAT_SYSTEM, 0);
    app_register_window("Recovery", "recovery", rescue, CAT_SYSTEM, 0);
    app_register_window("Install", "install", setup, CAT_SYSTEM, live ? APP_DOCK | APP_DESKTOP : 0);
    app_register_action("Image Viewer", "viewer", viewer, viewer_launch, CAT_ACCESSORIES, 0);
    app_register_action("Archive Manager", "archive", archive, archive_launch, CAT_ACCESSORIES, 0);
    app_register_action("Screenshot", "screenshot", 0, screenshot_take, CAT_ACCESSORIES, 0);
    app_register_window("Help", "help", help, CAT_ACCESSORIES, APP_DOCK);
    app_register_window("About", "about", about, CAT_SETTINGS, 0);
    session_init();
    kprintf("[OK] Desktop: window manager, %d apps, theme %s, %s mode\n", app_count(), theme_name(settings.theme),
            mode_name(settings.mode));
}

uint64_t boot_ms;

static void apply_boot_scheduler(void) {
    static const char *names[] = { "fcfs", "sjf", "priority", "rr", "mlfq" };
    char value[16];
    int changed = 0;
    if (boot_option("sched", value, sizeof value)) {
        for (int i = 0; i < 5; i++)
            if (strcmp(value, names[i]) == 0) {
                settings.policy = i;
                changed = 1;
            }
    }
    if (boot_option("quantum", value, sizeof value)) {
        int q = 0;
        for (const char *p = value; *p >= '0' && *p <= '9'; p++)
            q = q * 10 + (*p - '0');
        if (q >= 1 && q <= 1000) {
            settings.quantum_ms = q;
            changed = 1;
        }
    }
    if (changed) {
        settings_apply();
        kprintf("[OK] Scheduler from boot options: %s, %d ms quantum\n",
                sched_policy_name(settings.policy), settings.quantum_ms);
    }
}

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
    char verbose[8];
    if (!boot_option("verbose", verbose, sizeof verbose) && !boot_flag_off("gui")) {
        console_quiet = 1;
        console_splash();
    }
    kprintf("=================================\n");
    kprintf("             x86_64-os\n");
    kprintf("=================================\n\n");
    kprintf("Bootloader: Limine %s (%s)\n", bi->loader_version, bi->uefi ? "UEFI" : "BIOS");
    kprintf("Architecture: x86_64\n");
    kprintf("Kernel: x86_64-os %s\n", KERNEL_VERSION);
    if (bi->cmdline[0])
        kprintf("Boot options: %s\n", bi->cmdline);
    kprintf("\n");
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

    if (ps2_present()) {
        keyboard_init();
        mouse_init();
        kprintf("[OK] PS/2 keyboard and mouse\n");
    } else {
        kprintf("[--] No PS/2 controller, using USB input only\n");
    }

    cpu_init();
    sched_init();
    thread_create("kworker1", worker, (void *)1);
    thread_create("kworker2", worker, (void *)2);

    char memtest_value[8];
    if (boot_option("memtest", memtest_value, sizeof memtest_value)) {
        struct memtest_result mt;
        memtest_run(&mt);
    }

    acpi_init();
    pci_scan();
    if (!boot_flag_off("disk"))
        blk_init();
    if (!boot_flag_off("net"))
        net_init();
    if (!boot_flag_off("usb"))
        usb_init();
    tty_init();
    syscall_init();
    smp_init();
    vfs_init(bi->initrd, bi->initrd_size);
    vfs_mount_disk();
    if (!boot_flag_off("sound"))
        hda_init();
    char installed[8];
    if (boot_option("installed", installed, sizeof installed))
        vfs_load_installed();

    int gui = !boot_flag_off("gui");
    if (gui) {
        gui_init();
        char value[8];
        const char *start_app = boot_option("recovery", value, sizeof value) ? "Recovery"
                              : boot_option("install", value, sizeof value) ? "Install" : 0;
        for (int i = 0; start_app && i < app_count(); i++)
            if (strcmp(app_get(i)->name, start_app) == 0)
                app_launch(i);
        wm_start();
    } else {
        settings_load();
        settings_apply();
        kprintf("[OK] Text mode: desktop disabled by boot option\n");
    }
    apply_boot_scheduler();

    boot_ms = uptime_ms();
    kprintf("[OK] Kernel initialized in %lu ms\n\n", boot_ms);
    if (gui)
        console_hook = term_console_putc;
    const char *init_argv[] = { "init" };
    if (process_spawn("/bin/init", 1, init_argv) < 0)
        panic("could not start /bin/init");

    for (;;) {
        struct input_event ev;
        while (input_pop(&ev)) {
            if (ev.type == INPUT_MOUSE) {
                if (gui && ev.wheel)
                    wm_wheel(ev.wheel);
                if (gui && ev.absolute)
                    wm_mouse_at(ev.x, ev.y, ev.buttons);
                else if (gui)
                    wm_mouse(ev.dx, ev.dy, ev.buttons);
            } else if (ev.pressed) {
                if (ev.key == KEY_F1) {
                    kprintf("\nWriting to an unmapped address...\n");
                    *(volatile uint64_t *)0x0000700000000000ULL = 1;
                } else if (gui) {
                    wm_key(ev.key);
                } else if (ev.key < 0x80) {
                    tty_input((char)ev.key);
                } else {
                    tty_key(ev.key);
                }
            }
        }
        input_wait();
    }
}
