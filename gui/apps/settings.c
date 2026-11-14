#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/settings.h>
#include <gui/session.h>
#include <gui/desktop.h>
#include <gui/taskbar.h>
#include <gui/notification.h>
#include <process/scheduler.h>
#include <kernel/syscall.h>
#include <kernel/boot_info.h>
#include <drivers/framebuffer.h>
#include <arch/cpu.h>
#include <mm/pmm.h>
#include <net/net.h>
#include <lib/printf.h>
#include <lib/string.h>

#define SIDE_W 170
#define ROW    44

enum { PAGE_APPEARANCE, PAGE_NETWORK, PAGE_DISPLAY, PAGE_TIME, PAGE_PERFORMANCE, PAGE_USERS, PAGE_ABOUT, PAGES };

static const char *const page_names[PAGES] = {
    "Appearance", "Network", "Display", "Date & Time", "Performance", "Users", "About",
};
static const uint32_t page_dots[PAGES] = {
    0xA06EE6, 0x5AB4F0, 0x4FC98A, 0xF0B43C, 0xE6505A, 0x5AA6FF, 0x8C98BE,
};
static const char *const policies[] = { "FCFS", "SJF", "Priority", "RR", "MLFQ" };
static const char *const theme_titles[THEMES] = { "Night Blue", "Aurora", "Dusk", "Midnight" };

static int page;

static void row_label(struct surface *s, int x, int y, const char *label, const char *value) {
    gfx_text(s, x, y, label, UI_DIM);
    if (value)
        gfx_text(s, x + 150, y, value, UI_TEXT);
}

static void ip_text(uint32_t ip, char *out, int size) {
    ksnprintf(out, size, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

static void draw_appearance(struct surface *s, int x, int y, int w) {
    ui_title(s, x, y, "Theme");
    for (int i = 0; i < THEMES; i++) {
        int cx = x + i * 112, cy = y + 28;
        int saved = settings.theme;
        settings.theme = i;
        uint32_t a = theme_color(0), b = theme_color(2), c = theme_color(3);
        settings.theme = saved;
        gfx_round(s, cx, cy, 100, 64, 8, c, 255);
        gfx_round(s, cx + 6, cy + 30, 88, 28, 6, b, 255);
        gfx_round(s, cx + 30, cy + 10, 40, 14, 5, a, 255);
        if (i == settings.theme)
            gfx_round_frame(s, cx - 2, cy - 2, 104, 68, 10, 0xFFFFFF, 255);
        ui_text_fit(s, cx + 2, cy + 72, 100, theme_titles[i], i == settings.theme ? UI_TEXT : UI_DIM);
    }
    ui_title(s, x, y + 130, "Accent colour");
    for (int i = 0; i < THEMES; i++) {
        int saved = settings.theme;
        settings.theme = i;
        uint32_t a = theme_color(0);
        settings.theme = saved;
        gfx_circle(s, x + 12 + i * 34, y + 166, 11, a);
        if (i == settings.theme)
            gfx_circle(s, x + 12 + i * 34, y + 166, 4, 0xFFFFFF);
    }
    gfx_text(s, x, y + 196, "The accent colour follows the theme.", UI_DIM);
    ui_title(s, x, y + 230, "Wallpaper");
    gfx_text(s, x, y + 254, "Night lake, drawn for the selected theme", UI_DIM);
    (void)w;
}

static void draw_network(struct surface *s, int x, int y, int w) {
    char line[64];
    ui_card(s, x, y, w, 120);
    gfx_circle(s, x + 26, y + 26, 10, net_cfg.up ? UI_GOOD : UI_BAD);
    ui_title(s, x + 46, y + 18, "Ethernet (virtio-net)");
    gfx_text(s, x + w - 110, y + 18, net_cfg.up ? "Connected" : "No link", net_cfg.up ? UI_GOOD : UI_BAD);
    ip_text(net_cfg.ip, line, sizeof line);
    row_label(s, x + 16, y + 50, "IP address", net_cfg.ip ? line : "not configured");
    ip_text(net_cfg.gateway, line, sizeof line);
    row_label(s, x + 16, y + 72, "Gateway", net_cfg.gateway ? line : "-");
    ip_text(net_cfg.dns, line, sizeof line);
    row_label(s, x + 16, y + 94, "DNS", net_cfg.dns ? line : "-");
    ui_card(s, x, y + 134, w, 70);
    gfx_circle(s, x + 26, y + 160, 10, 0x3A4466);
    ui_title(s, x + 46, y + 152, "Wi-Fi");
    gfx_text(s, x + 46, y + 174, "No Wi-Fi adapter was found.", UI_DIM);
    ksnprintf(line, sizeof line, "%02x:%02x:%02x:%02x:%02x:%02x", net_cfg.mac[0], net_cfg.mac[1], net_cfg.mac[2],
              net_cfg.mac[3], net_cfg.mac[4], net_cfg.mac[5]);
    row_label(s, x, y + 222, "MAC address", line);
    ksnprintf(line, sizeof line, "%lu received, %lu sent", net_cfg.rx_packets, net_cfg.tx_packets);
    row_label(s, x, y + 244, "Packets", line);
}

static void draw_display(struct surface *s, int x, int y, int w) {
    char line[64];
    ui_card(s, x, y, w, 140);
    gfx_round(s, x + 16, y + 20, 120, 76, 6, 0x26304F, 255);
    gfx_round(s, x + 22, y + 26, 108, 64, 4, theme_color(2), 255);
    ksnprintf(line, sizeof line, "%lu x %lu", fb.width, fb.height);
    row_label(s, x + 160, y + 24, "Resolution", line);
    row_label(s, x + 160, y + 48, "Colour depth", "32 bits");
    row_label(s, x + 160, y + 72, "Scale", "100%");
    row_label(s, x + 160, y + 96, "Output", "Boot framebuffer");
    gfx_text(s, x, y + 160, "The resolution is set by the firmware at boot.", UI_DIM);
}

static void draw_time(struct surface *s, int x, int y, int w) {
    char line[64];
    struct rtc_time t;
    int wd;
    clock_local(&t, &wd);
    ui_card(s, x, y, w, 90);
    ksnprintf(line, sizeof line, "%02d:%02d:%02d", t.hour, t.minute, t.second);
    ui_title(s, x + 16, y + 18, line);
    ksnprintf(line, sizeof line, "%04d-%02d-%02d", t.year, t.month, t.day);
    gfx_text(s, x + 16, y + 44, line, UI_DIM);
    row_label(s, x, y + 112, "Time zone", 0);
    ui_button(s, x + 150, y + 106, 30, 28, "-", 0);
    int tz = settings.tz_minutes / 60;
    ksnprintf(line, sizeof line, "UTC%s%d", tz < 0 ? "-" : "+", tz < 0 ? -tz : tz);
    gfx_text(s, x + 194, y + 112, line, UI_TEXT);
    ui_button(s, x + 262, y + 106, 30, 28, "+", 0);
}

static void draw_performance(struct surface *s, int x, int y, int w) {
    char line[64];
    row_label(s, x, y + 6, "Scheduler", 0);
    for (int i = 0; i < 5; i++)
        ui_button(s, x + 110 + i * 76, y, 70, 28, policies[i], i == settings.policy);
    row_label(s, x, y + 52, "Time slice", 0);
    ui_button(s, x + 110, y + 46, 30, 28, "-", 0);
    ksnprintf(line, sizeof line, "%d ms", settings.quantum_ms);
    gfx_text(s, x + 154, y + 52, line, UI_TEXT);
    ui_button(s, x + 222, y + 46, 30, 28, "+", 0);
    gfx_text(s, x, y + 96, "Round Robin suits desktop use. MLFQ favours", UI_DIM);
    gfx_text(s, x, y + 114, "interactive programs over long computations.", UI_DIM);
    (void)w;
}

static void draw_users(struct surface *s, int x, int y, int w) {
    ui_card(s, x, y, w, 90);
    gfx_circle(s, x + 40, y + 45, 26, ui_accent());
    gfx_circle(s, x + 40, y + 38, 9, 0xFFFFFF);
    gfx_round(s, x + 26, y + 50, 28, 14, 7, 0xFFFFFF, 255);
    ui_title(s, x + 84, y + 28, session_name());
    char line[64];
    ksnprintf(line, sizeof line, "uid %u, home %s", session_uid(), session_home());
    gfx_text(s, x + 84, y + 50, line, UI_DIM);
    ui_button(s, x, y + 110, 130, 30, "Lock screen", 1);
    gfx_text(s, x, y + 160, "Add users with useradd, change passwords with", UI_DIM);
    gfx_text(s, x, y + 178, "passwd in the Terminal.", UI_DIM);
}

static void draw_about(struct surface *s, int x, int y, int w) {
    char line[96], cpu[64];
    gfx_star(s, x + 40, y + 36, 30, 0xFFF0A0, 0xF09628);
    ui_title(s, x + 86, y + 18, "x86_64-os");
    gfx_text(s, x + 86, y + 40, "Version " KERNEL_VERSION, UI_DIM);
    ui_card(s, x, y + 80, w, 150);
    cpu_brand(cpu, sizeof cpu);
    row_label(s, x + 16, y + 96, "Processor", 0);
    ui_text_fit(s, x + 166, y + 96, w - 176, cpu, UI_TEXT);
    uint64_t total = pmm_total_pages() * PAGE_SIZE / (1024 * 1024);
    ksnprintf(line, sizeof line, "%lu MB", total);
    row_label(s, x + 16, y + 120, "Memory", line);
    row_label(s, x + 16, y + 144, "Boot", boot_info()->uefi ? "UEFI via Limine" : "BIOS via Limine");
    row_label(s, x + 16, y + 168, "Device name", settings.hostname);
    row_label(s, x + 16, y + 192, "Kernel", "x86_64-os kernel " KERNEL_VERSION);
}

static void settings_draw(struct window *w, struct surface *s, int x, int y) {
    ui_background(s, x, y, w->w, w->h);
    ui_sidebar(s, x, y, SIDE_W, w->h);
    gfx_text(s, x + 16, y + 14, "Settings", UI_TEXT);
    for (int i = 0; i < PAGES; i++)
        ui_side_item(s, x, y + 44 + i * 32, SIDE_W, page_names[i], page_dots[i], i == page);
    int px = x + SIDE_W + 24, py = y + 18, pw = w->w - SIDE_W - 48;
    ui_title(s, px, py, page_names[page]);
    gfx_fill(s, px, py + 24, pw, 1, UI_LINE);
    py += 40;
    switch (page) {
    case PAGE_APPEARANCE: draw_appearance(s, px, py, pw); break;
    case PAGE_NETWORK: draw_network(s, px, py, pw); break;
    case PAGE_DISPLAY: draw_display(s, px, py, pw); break;
    case PAGE_TIME: draw_time(s, px, py, pw); break;
    case PAGE_PERFORMANCE: draw_performance(s, px, py, pw); break;
    case PAGE_USERS: draw_users(s, px, py, pw); break;
    default: draw_about(s, px, py, pw); break;
    }
    if (page != PAGE_ABOUT && page != PAGE_NETWORK && page != PAGE_DISPLAY && page != PAGE_USERS)
        ui_button(s, x + w->w - 110, y + w->h - 46, 90, 30, "Save", 1);
}

static void settings_click(struct window *w, int x, int y) {
    if (x < SIDE_W) {
        for (int i = 0; i < PAGES; i++)
            if (ui_hit(x, y, 0, 44 + i * 32, SIDE_W, 30))
                page = i;
        return;
    }
    int px = x - SIDE_W - 24, py = y - 58;
    if (page == PAGE_APPEARANCE) {
        for (int i = 0; i < THEMES; i++)
            if (ui_hit(px, py, i * 112, 28, 100, 90) || ui_hit(px, py, i * 34, 154, 24, 24)) {
                settings.theme = i;
                desktop_redraw();
                wm_dirty();
            }
    } else if (page == PAGE_TIME) {
        if (ui_hit(px, py, 150, 106, 30, 28) && settings.tz_minutes > -12 * 60)
            settings.tz_minutes -= 60;
        if (ui_hit(px, py, 262, 106, 30, 28) && settings.tz_minutes < 14 * 60)
            settings.tz_minutes += 60;
    } else if (page == PAGE_PERFORMANCE) {
        for (int i = 0; i < 5; i++)
            if (ui_hit(px, py, 110 + i * 76, 0, 70, 28)) {
                settings.policy = i;
                settings_apply();
                notify("Scheduler: %s", sched_policy_name(i));
            }
        if (ui_hit(px, py, 110, 46, 30, 28) && settings.quantum_ms > 1) {
            settings.quantum_ms = settings.quantum_ms > 10 ? settings.quantum_ms - 5 : settings.quantum_ms - 1;
            settings_apply();
        }
        if (ui_hit(px, py, 222, 46, 30, 28) && settings.quantum_ms < 200) {
            settings.quantum_ms = settings.quantum_ms >= 10 ? settings.quantum_ms + 5 : settings.quantum_ms + 1;
            settings_apply();
        }
    } else if (page == PAGE_USERS) {
        if (ui_hit(px, py, 0, 110, 130, 30))
            session_lock();
    }
    if (ui_hit(x, y, w->w - 110, w->h - 46, 90, 30) && page != PAGE_ABOUT && page != PAGE_NETWORK
        && page != PAGE_DISPLAY && page != PAGE_USERS)
        notify(settings_save() == 0 ? "Settings saved to /etc/config" : "Could not save settings");
}

struct window *settings_create(int x, int y) {
    struct window *w = wm_create("Settings", x, y, 660, 420);
    w->draw = settings_draw;
    w->click = settings_click;
    w->resizable = 0;
    return w;
}
