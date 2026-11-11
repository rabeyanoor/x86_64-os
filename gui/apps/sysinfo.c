#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/widgets.h>
#include <kernel/syscall.h>
#include <kernel/boot_info.h>
#include <arch/cpu.h>
#include <mm/pmm.h>
#include <drivers/timer.h>
#include <lib/printf.h>

static void sysinfo_draw(struct window *w, struct surface *s, int x, int y) {
    char line[96], cpu[64];
    uint64_t up = uptime_ms() / 1000;
    uint64_t total = pmm_total_pages() * PAGE_SIZE / (1024 * 1024);
    uint64_t freem = pmm_free_pages() * PAGE_SIZE / (1024 * 1024);
    cpu_brand(cpu, sizeof cpu);
    gfx_text(s, x + 10, y + 8, "MiniOS " KERNEL_VERSION, rgb(35, 85, 170));
    ksnprintf(line, sizeof line, "Boot:    %s via Limine", boot_info()->uefi ? "UEFI" : "BIOS");
    gfx_text(s, x + 10, y + 30, line, rgb(30, 35, 45));
    ksnprintf(line, sizeof line, "CPU:     %s", cpu);
    gfx_text(s, x + 10, y + 50, line, rgb(30, 35, 45));
    ksnprintf(line, sizeof line, "Uptime:  %lu:%02lu:%02lu", up / 3600, up / 60 % 60, up % 60);
    gfx_text(s, x + 10, y + 70, line, rgb(30, 35, 45));
    ksnprintf(line, sizeof line, "Memory:  %lu MB used of %lu MB", total - freem, total);
    gfx_text(s, x + 10, y + 90, line, rgb(30, 35, 45));
    widget_bar(s, x + 10, y + 112, w->w - 20, 12, total - freem, total, rgb(70, 130, 220));
}

struct window *sysinfo_create(int x, int y) {
    struct window *w = wm_create("System Info", x, y, 340, 136);
    w->draw = sysinfo_draw;
    return w;
}
