#include <gui/apps.h>
#include <arch/smp.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/settings.h>
#include <kernel/syscall.h>
#include <kernel/boot_info.h>
#include <drivers/framebuffer.h>
#include <drivers/timer.h>
#include <arch/cpu.h>
#include <mm/pmm.h>
#include <lib/printf.h>
#include <lib/string.h>

static void centered(struct surface *s, int x, int w, int y, const char *text, uint32_t c) {
    gfx_text(s, x + (w - gfx_text_width(text)) / 2, y, text, c);
}

static void about_draw(struct window *w, struct surface *s, int x, int y) {
    ui_background(s, x, y, w->w, w->h);
    gfx_vgradient(s, x, y, w->w, 150, gfx_mix(UI_BG, theme_color(0), 90), UI_BG);
    gfx_star(s, x + w->w / 2, y + 58, 40, 0xFFF0A0, 0xF09628);
    const char *name = "x86_64-os";
    gfx_text_big(s, x + (w->w - gfx_text_big_width(name, 2)) / 2, y + 102, name, UI_TEXT, 2);
    centered(s, x, w->w, y + 142, "Version " KERNEL_VERSION, UI_DIM);
    centered(s, x, w->w, y + 162, "Build. Use. Belong.", ui_accent());
    int cx = x + 30, cw = w->w - 60, cy = y + 192;
    ui_card(s, cx, cy, cw, 128);
    char cpu[64], line[64];
    cpu_describe(cpu, sizeof cpu);
    const char *labels[] = { "Processor", "Memory", "Graphics", "Boot", "Up time" };
    char values[5][64];
    strncpy(values[0], cpu, 63);
    values[0][63] = 0;
    ksnprintf(values[1], 64, "%lu MB", pmm_total_pages() * PAGE_SIZE / (1024 * 1024));
    ksnprintf(values[2], 64, "Framebuffer %lux%lu", fb.width, fb.height);
    ksnprintf(values[3], 64, "%s, Limine %s", boot_info()->uefi ? "UEFI" : "BIOS", boot_info()->loader_version);
    uint64_t up = uptime_ms() / 1000;
    ksnprintf(values[4], 64, "%lu h %lu min", up / 3600, up / 60 % 60);
    for (int i = 0; i < 5; i++) {
        gfx_text(s, cx + 16, cy + 12 + i * 22, labels[i], UI_DIM);
        ui_text_fit(s, cx + 130, cy + 12 + i * 22, cw - 146, values[i], UI_TEXT);
    }
    ksnprintf(line, sizeof line, "Kernel x86_64-os %s, MIT License", KERNEL_VERSION);
    centered(s, x, w->w, y + w->h - 44, line, UI_DIM);
    centered(s, x, w->w, y + w->h - 24, "(c) 2026 The x86_64-os Project", UI_DIM);
}

struct window *about_create(int x, int y) {
    struct window *w = wm_create("About x86_64-os", x, y, 440, 410);
    w->draw = about_draw;
    w->resizable = 0;
    return w;
}
