#include <gui/apps.h>
#include <arch/smp.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <kernel/syscall.h>
#include <kernel/boot_info.h>
#include <drivers/framebuffer.h>
#include <drivers/virtio_blk.h>
#include <drivers/pci.h>
#include <drivers/ps2.h>
#include <drivers/usb.h>
#include <drivers/serial.h>
#include <drivers/timer.h>
#include <arch/cpu.h>
#include <mm/pmm.h>
#include <net/net.h>
#include <lib/printf.h>
#include <lib/string.h>

enum { WORKS, LIMITED, MISSING };

struct item {
    const char *name;
    char detail[64];
    int state;
};

#define ITEMS 8

static struct item items[ITEMS];
static uint64_t checked_at;

static void detect(void) {
    int i = 0;
    items[i].name = "Processor";
    cpu_describe(items[i].detail, sizeof items[i].detail);
    items[i++].state = WORKS;

    uint64_t mb = pmm_total_pages() * PAGE_SIZE / (1024 * 1024);
    items[i].name = "Memory";
    ksnprintf(items[i].detail, sizeof items[i].detail, "%lu MB", mb);
    items[i++].state = mb >= 256 ? WORKS : LIMITED;

    items[i].name = "Storage";
    if (blk_present()) {
        ksnprintf(items[i].detail, sizeof items[i].detail, "%s (%s), %lu MB", blk_model(), blk_bus(),
                  blk_sectors() / 2048);
        items[i].state = WORKS;
    } else if (pci_count_class(0x01)) {
        strcpy(items[i].detail, "disk controller found, no driver yet");
        items[i].state = LIMITED;
    } else {
        strcpy(items[i].detail, "no disk attached");
        items[i].state = MISSING;
    }
    i++;

    items[i].name = "Graphics";
    ksnprintf(items[i].detail, sizeof items[i].detail, "framebuffer %lux%lu", fb.width, fb.height);
    items[i++].state = WORKS;

    items[i].name = "Network";
    if (net_cfg.up) {
        strcpy(items[i].detail, "virtio-net, connected");
        items[i].state = WORKS;
    } else if (pci_count_class(0x02)) {
        strcpy(items[i].detail, "adapter found, no driver yet");
        items[i].state = LIMITED;
    } else {
        strcpy(items[i].detail, "no network adapter");
        items[i].state = MISSING;
    }
    i++;

    int usb = 0;
    for (int k = 0; usb_get(k); k++)
        usb++;
    items[i].name = "Input";
    ksnprintf(items[i].detail, sizeof items[i].detail, "%s%s", ps2_present() ? "PS/2 keyboard and mouse" : "",
              usb ? (ps2_present() ? ", USB" : "USB keyboard and mouse") : "");
    items[i++].state = ps2_present() || usb ? WORKS : MISSING;

    items[i].name = "USB";
    ksnprintf(items[i].detail, sizeof items[i].detail, "%d device%s on UHCI", usb, usb == 1 ? "" : "s");
    items[i++].state = WORKS;

    items[i].name = "Audio";
    if (pci_count_class(0x04)) {
        strcpy(items[i].detail, "audio device found, no driver yet");
        items[i].state = LIMITED;
    } else {
        strcpy(items[i].detail, "no audio device");
        items[i].state = MISSING;
    }
    checked_at = uptime_ms();
    int works = 0, limited = 0;
    for (int k = 0; k < ITEMS; k++) {
        works += items[k].state == WORKS;
        limited += items[k].state != WORKS;
    }
    char line[64];
    ksnprintf(line, sizeof line, "hardware: %d working, %d limited\n", works, limited);
    serial_write(line);
}

static int essential_ok(void) {
    return items[0].state == WORKS && items[1].state == WORKS && items[3].state == WORKS && items[5].state == WORKS;
}

static void hardware_draw(struct window *w, struct surface *s, int x, int y) {
    if (!checked_at)
        detect();
    ui_background(s, x, y, w->w, w->h);
    int ok = essential_ok();
    if (ok)
        ui_check(s, x + 50, y + 50, 28, UI_GOOD);
    else
        gfx_circle(s, x + 50, y + 50, 28, UI_WARN);
    ui_title(s, x + 96, y + 30, ok ? "Your system is compatible!" : "Some essential hardware is missing");
    gfx_text(s, x + 96, y + 54, ok ? "All essential hardware is working." : "x86_64-os may not run well here.",
             ok ? UI_GOOD : UI_WARN);
    int ry = y + 96;
    for (int i = 0; i < ITEMS; i++, ry += 30) {
        uint32_t c = items[i].state == WORKS ? UI_GOOD : items[i].state == LIMITED ? UI_WARN : 0x5A6488;
        if (items[i].state == WORKS)
            ui_check(s, x + 30, ry + 8, 8, c);
        else
            gfx_circle(s, x + 30, ry + 8, 8, c);
        gfx_text(s, x + 50, ry, items[i].name, UI_TEXT);
        ui_text_fit(s, x + 150, ry, w->w - 170, items[i].detail, items[i].state == WORKS ? UI_DIM : c);
    }
    ui_button(s, x + w->w - 180, y + w->h - 46, 160, 30, "Run Diagnostics", 1);
    gfx_text(s, x + 20, y + w->h - 39, boot_info()->uefi ? "Booted with UEFI" : "Booted with BIOS", UI_DIM);
}

static void hardware_click(struct window *w, int x, int y) {
    if (ui_hit(x, y, w->w - 180, w->h - 46, 160, 30))
        detect();
}

struct window *hardware_create(int x, int y) {
    struct window *w = wm_create("Hardware", x, y, 520, 400);
    w->draw = hardware_draw;
    w->click = hardware_click;
    w->resizable = 0;
    return w;
}
