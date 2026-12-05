#include <gui/apps.h>
#include <arch/smp.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/settings.h>
#include <gui/session.h>
#include <gui/desktop.h>
#include <gui/taskbar.h>
#include <gui/launcher.h>
#include <gui/notification.h>
#include <process/scheduler.h>
#include <kernel/syscall.h>
#include <kernel/boot_info.h>
#include <drivers/framebuffer.h>
#include <drivers/serial.h>
#include <drivers/pci.h>
#include <drivers/usb.h>
#include <drivers/sound.h>
#include <process/process.h>
#include <arch/cpu.h>
#include <arch/power.h>
#include <mm/pmm.h>
#include <net/net.h>
#include <lib/printf.h>
#include <lib/string.h>

#define SIDE_W 180
#define ITEM_H 28

enum {
    PAGE_APPEARANCE, PAGE_NETWORK, PAGE_BLUETOOTH, PAGE_DISPLAY, PAGE_SOUND, PAGE_POWER, PAGE_NOTIFICATIONS,
    PAGE_ACCESSIBILITY, PAGE_TIME, PAGE_LANGUAGE, PAGE_PERFORMANCE, PAGE_USERS, PAGE_ABOUT, PAGES
};

static const char *const page_names[PAGES] = {
    "Appearance", "Network", "Bluetooth", "Display", "Sound", "Power", "Notifications", "Accessibility",
    "Date & Time", "Language & Region", "Performance", "Users", "About",
};
static const uint32_t page_dots[PAGES] = {
    0xA06EE6, 0x5AB4F0, 0x3B82F6, 0x4FC98A, 0xE070C0, 0xF0B43C, 0xE6505A, 0x5AA6FF, 0xF09628, 0x46C8DC,
    0xDC463C, 0x7C8CFF, 0x8C98BE,
};
static const char *const policies[] = { "FCFS", "SJF", "Priority", "RR", "MLFQ" };
static const char *const theme_titles[THEMES] = { "Night Blue", "Aurora", "Dusk", "Midnight" };
static const char *const mode_titles[MODES] = { "Dark", "Light", "High contrast" };

static int page;

static int savable(void) {
    return page != PAGE_ABOUT && page != PAGE_NETWORK && page != PAGE_DISPLAY && page != PAGE_USERS
        && page != PAGE_BLUETOOTH && page != PAGE_POWER;
}

static void row_label(struct surface *s, int x, int y, const char *label, const char *value) {
    gfx_text(s, x, y, label, UI_DIM);
    if (value)
        gfx_text(s, x + 160, y, value, UI_TEXT);
}

static void ip_text(uint32_t ip, char *out, int size) {
    ksnprintf(out, size, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

static void toggle_row(struct surface *s, int x, int y, int w, const char *title, const char *hint, int on) {
    ui_card(s, x, y, w, 56);
    gfx_text(s, x + 16, y + 10, title, UI_TEXT);
    ui_text_fit(s, x + 16, y + 30, w - 90, hint, UI_DIM);
    ui_toggle(s, x + w - 60, y + 17, on);
}

static int toggle_hit(int px, int py, int y, int w) {
    return ui_hit(px, py, w - 70, y + 8, 60, 40);
}

static uint32_t theme_accent(int i) {
    int saved = settings.theme;
    settings.theme = i;
    uint32_t a = theme_color(0);
    settings.theme = saved;
    return a;
}

static void draw_appearance(struct surface *s, int x, int y, int w) {
    ui_title(s, x, y, "Mode");
    for (int i = 0; i < MODES; i++) {
        int cx = x + i * 150, cy = y + 26;
        uint32_t bg = i == MODE_LIGHT ? 0xF3F5FA : i == MODE_CONTRAST ? 0x000000 : 0x101630;
        uint32_t fg = i == MODE_LIGHT ? 0xD5DCEB : i == MODE_CONTRAST ? 0xFFFFFF : 0x26304F;
        gfx_round(s, cx, cy, 136, 70, 8, bg, 255);
        gfx_round(s, cx + 8, cy + 8, 120, 12, 4, fg, 255);
        gfx_round(s, cx + 8, cy + 26, 50, 36, 4, fg, 255);
        gfx_round(s, cx + 66, cy + 26, 62, 14, 4, ui_accent(), 255);
        gfx_round_frame(s, cx - 2, cy - 2, 140, 74, 10, i == settings.mode ? ui_accent() : UI_LINE, 255);
        ui_text_fit(s, cx + 2, cy + 78, 136, mode_titles[i], i == settings.mode ? UI_TEXT : UI_DIM);
    }
    ui_title(s, x, y + 126, "Theme");
    for (int i = 0; i < THEMES; i++) {
        int cx = x + i * 112, cy = y + 152;
        int saved = settings.theme;
        settings.theme = i;
        uint32_t a = theme_color(0), b = theme_color(2), c = theme_color(3);
        settings.theme = saved;
        gfx_round(s, cx, cy, 100, 56, 8, c, 255);
        gfx_round(s, cx + 6, cy + 26, 88, 24, 6, b, 255);
        gfx_round(s, cx + 30, cy + 8, 40, 12, 5, a, 255);
        if (i == settings.theme)
            gfx_round_frame(s, cx - 2, cy - 2, 104, 60, 10, ui_accent(), 255);
        ui_text_fit(s, cx + 2, cy + 62, 100, theme_titles[i], i == settings.theme ? UI_TEXT : UI_DIM);
    }
    ui_title(s, x, y + 244, "Accent colour");
    for (int i = 0; i < THEMES; i++) {
        gfx_circle(s, x + 12 + i * 34, y + 278, 11, theme_accent(i));
        if (i == settings.theme)
            gfx_circle(s, x + 12 + i * 34, y + 278, 4, 0xFFFFFF);
    }
    gfx_text(s, x + 150, y + 270, "Wallpaper: the lake, by day in light mode", UI_DIM);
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
    ui_card(s, x, y + 134, w, 64);
    gfx_circle(s, x + 26, y + 160, 10, UI_MUTED);
    ui_title(s, x + 46, y + 148, "Wi-Fi");
    gfx_text(s, x + 46, y + 170, "No Wi-Fi adapter was found.", UI_DIM);
    ksnprintf(line, sizeof line, "%02x:%02x:%02x:%02x:%02x:%02x", net_cfg.mac[0], net_cfg.mac[1], net_cfg.mac[2],
              net_cfg.mac[3], net_cfg.mac[4], net_cfg.mac[5]);
    row_label(s, x, y + 214, "MAC address", line);
    ksnprintf(line, sizeof line, "%lu received, %lu sent", net_cfg.rx_packets, net_cfg.tx_packets);
    row_label(s, x, y + 236, "Packets", line);
    row_label(s, x, y + 258, "Firewall", settings.firewall ? "on (open Security to change)" : "off");
}

static int usb_class_count(uint8_t cls) {
    int n = 0;
    for (int i = 0; usb_get(i); i++)
        n += usb_get(i)->cls == cls;
    return n;
}

static void draw_bluetooth(struct surface *s, int x, int y, int w) {
    int usb = usb_class_count(0xE0);
    toggle_row(s, x, y, w, "Bluetooth", usb ? "Adapter found; a driver is not available yet."
                                            : "No Bluetooth adapter was found.", 0);
    gfx_text(s, x, y + 76, "Bluetooth devices appear here once a driver for", UI_DIM);
    gfx_text(s, x, y + 94, "the adapter is part of x86_64-os.", UI_DIM);
}

static void draw_display(struct surface *s, int x, int y, int w) {
    char line[64];
    ui_card(s, x, y, w, 140);
    gfx_round(s, x + 16, y + 20, 120, 76, 6, UI_TRACK, 255);
    gfx_round(s, x + 22, y + 26, 108, 64, 4, theme_color(2), 255);
    ksnprintf(line, sizeof line, "%lu x %lu", fb.width, fb.height);
    row_label(s, x + 160, y + 24, "Resolution", 0);
    gfx_text(s, x + 290, y + 24, line, UI_TEXT);
    row_label(s, x + 160, y + 48, "Colour depth", 0);
    gfx_text(s, x + 290, y + 48, "32 bits", UI_TEXT);
    row_label(s, x + 160, y + 72, "Scale", 0);
    gfx_text(s, x + 290, y + 72, "100%", UI_TEXT);
    row_label(s, x + 160, y + 96, "Output", 0);
    gfx_text(s, x + 290, y + 96, "Boot framebuffer", UI_TEXT);
    gfx_text(s, x, y + 160, "The resolution is set by the firmware at boot.", UI_DIM);
}

static void draw_sound(struct surface *s, int x, int y, int w) {
    const struct sound_info *snd = sound();
    int found = pci_count_class(0x04);
    char line[96];
    ui_card(s, x, y, w, 90);
    gfx_circle(s, x + 26, y + 26, 10, snd->present ? UI_GOOD : found ? UI_WARN : UI_MUTED);
    ui_title(s, x + 46, y + 18, "Output device");
    if (snd->present) {
        ksnprintf(line, sizeof line, "%s, %s", snd->codec, snd->output);
        ui_text_fit(s, x + 46, y + 42, w - 60, line, UI_DIM);
        gfx_text(s, x + 46, y + 62, "48 kHz, 16-bit stereo", UI_DIM);
    } else {
        gfx_text(s, x + 46, y + 42, found ? "Audio hardware found; it is not supported yet." : "No audio device was found.",
                 UI_DIM);
        return;
    }
    ui_card(s, x, y + 106, w, 70);
    gfx_text(s, x + 16, y + 118, "Volume", UI_TEXT);
    ui_button(s, x + 16, y + 138, 30, 26, "-", 0);
    ui_progress(s, x + 56, y + 147, w - 190, 8, settings.mute ? 0 : settings.volume);
    ui_button(s, x + w - 124, y + 138, 30, 26, "+", 0);
    ksnprintf(line, sizeof line, "%d%%", settings.volume);
    gfx_text(s, x + w - 84, y + 143, settings.mute ? "Muted" : line, UI_DIM);
    toggle_row(s, x, y + 192, w, "Sound", "Turn all sound on or off", !settings.mute);
    ui_button(s, x, y + 264, 150, 34, "Test Sound", 1);
}

static void draw_power(struct surface *s, int x, int y, int w) {
    ui_card(s, x, y, w, 70);
    ui_title(s, x + 16, y + 14, "Power source");
    gfx_text(s, x + 16, y + 38, "Mains power (no battery reported)", UI_DIM);
    ui_button(s, x, y + 90, 150, 34, "Lock Screen", 0);
    ui_button(s, x + 166, y + 90, 150, 34, "Restart", 0);
    ui_button(s, x + 332, y + 90, 150, 34, "Shut Down", 1);
    gfx_text(s, x, y + 146, "For a faster desktop on slow machines choose", UI_DIM);
    gfx_text(s, x, y + 164, "MLFQ on the Performance page.", UI_DIM);
}

static void draw_notifications(struct surface *s, int x, int y, int w) {
    toggle_row(s, x, y, w, "Show notifications", "Pop-ups at the top of the screen", !settings.quiet);
    gfx_text(s, x, y + 76, "When off, messages are still written to the", UI_DIM);
    gfx_text(s, x, y + 94, "system log (Recovery > Export System Log).", UI_DIM);
}

static void draw_accessibility(struct surface *s, int x, int y, int w) {
    toggle_row(s, x, y, w, "High contrast", "Black and white with a strong accent", settings.mode == MODE_CONTRAST);
    toggle_row(s, x, y + 66, w, "Large pointer", "Double-size mouse pointer", settings.large_pointer);
    gfx_text(s, x, y + 140, "Every app works with the keyboard: Tab moves", UI_DIM);
    gfx_text(s, x, y + 158, "between fields and Enter confirms. See Help.", UI_DIM);
}

static void draw_time(struct surface *s, int x, int y, int w) {
    char line[64];
    struct rtc_time t;
    int wd;
    clock_local(&t, &wd);
    ui_card(s, x, y, w, 90);
    ksnprintf(line, sizeof line, "%02d:%02d:%02d", t.hour, t.minute, t.second);
    gfx_text_big(s, x + 16, y + 14, line, UI_TEXT, 2);
    ksnprintf(line, sizeof line, "%04d-%02d-%02d", t.year, t.month, t.day);
    gfx_text(s, x + 16, y + 54, line, UI_DIM);
    row_label(s, x, y + 112, "Time zone", 0);
    ui_button(s, x + 150, y + 106, 30, 28, "-", 0);
    int tz = settings.tz_minutes / 60;
    ksnprintf(line, sizeof line, "UTC%s%d", tz < 0 ? "-" : "+", tz < 0 ? -tz : tz);
    gfx_text(s, x + 194, y + 112, line, UI_TEXT);
    ui_button(s, x + 262, y + 106, 30, 28, "+", 0);
}

static void draw_language(struct surface *s, int x, int y, int w) {
    ui_title(s, x, y, "Language");
    ui_radio(s, x, y + 30, "English (United States)", strcmp(settings.language, "en_US") == 0, 1);
    ui_radio(s, x, y + 56, "Bengali - planned", 0, 0);
    ui_title(s, x, y + 100, "Keyboard");
    ui_radio(s, x, y + 130, "English (US)", strcmp(settings.keyboard, "us") == 0, 1);
    ui_radio(s, x, y + 156, "Bengali (Bijoy) - planned", 0, 0);
    gfx_text(s, x, y + 200, "The interface font covers Latin text today.", UI_DIM);
    gfx_text(s, x, y + 218, "Bengali needs Unicode fonts, coming in a later release.", UI_DIM);
    (void)w;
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
    toggle_row(s, x, y + 156, w, "Sign in automatically", "Skip the sign-in screen when the computer starts",
               settings.autologin);
    gfx_text(s, x, y + 230, "Add users with useradd, change passwords with", UI_DIM);
    gfx_text(s, x, y + 248, "passwd in the Terminal.", UI_DIM);
}

static void draw_about(struct surface *s, int x, int y, int w) {
    char line[96], cpu[64];
    gfx_star(s, x + 40, y + 36, 30, 0xFFF0A0, 0xF09628);
    ui_title(s, x + 86, y + 18, "x86_64-os");
    gfx_text(s, x + 86, y + 40, "Version " KERNEL_VERSION, UI_DIM);
    ui_card(s, x, y + 80, w, 150);
    cpu_describe(cpu, sizeof cpu);
    row_label(s, x + 16, y + 96, "Processor", 0);
    ui_text_fit(s, x + 176, y + 96, w - 186, cpu, UI_TEXT);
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
    gfx_text(s, x + 16, y + 12, "Settings", UI_TEXT);
    for (int i = 0; i < PAGES; i++)
        ui_side_item(s, x, y + 40 + i * ITEM_H, SIDE_W, page_names[i], page_dots[i], i == page);
    int px = x + SIDE_W + 24, py = y + 18, pw = w->w - SIDE_W - 48;
    ui_section(s, px, py, pw, page_names[page]);
    py += 40;
    switch (page) {
    case PAGE_APPEARANCE: draw_appearance(s, px, py, pw); break;
    case PAGE_NETWORK: draw_network(s, px, py, pw); break;
    case PAGE_BLUETOOTH: draw_bluetooth(s, px, py, pw); break;
    case PAGE_DISPLAY: draw_display(s, px, py, pw); break;
    case PAGE_SOUND: draw_sound(s, px, py, pw); break;
    case PAGE_POWER: draw_power(s, px, py, pw); break;
    case PAGE_NOTIFICATIONS: draw_notifications(s, px, py, pw); break;
    case PAGE_ACCESSIBILITY: draw_accessibility(s, px, py, pw); break;
    case PAGE_TIME: draw_time(s, px, py, pw); break;
    case PAGE_LANGUAGE: draw_language(s, px, py, pw); break;
    case PAGE_PERFORMANCE: draw_performance(s, px, py, pw); break;
    case PAGE_USERS: draw_users(s, px, py, pw); break;
    default: draw_about(s, px, py, pw); break;
    }
    if (savable())
        ui_button(s, x + w->w - 110, y + w->h - 46, 90, 30, "Save", 1);
}

static void changed(void) {
    desktop_redraw();
    wm_dirty();
    char line[96];
    ksnprintf(line, sizeof line, "settings: theme %s mode %s pointer %s notifications %s\n", theme_name(settings.theme),
              mode_name(settings.mode), settings.large_pointer ? "large" : "normal", settings.quiet ? "quiet" : "show");
    serial_write(line);
}

static void settings_click(struct window *w, int x, int y) {
    if (x < SIDE_W) {
        for (int i = 0; i < PAGES; i++)
            if (ui_hit(x, y, 0, 40 + i * ITEM_H, SIDE_W, ITEM_H - 2))
                page = i;
        return;
    }
    int px = x - SIDE_W - 24, py = y - 58, pw = w->w - SIDE_W - 48;
    if (page == PAGE_APPEARANCE) {
        for (int i = 0; i < MODES; i++)
            if (ui_hit(px, py, i * 150, 26, 136, 96)) {
                settings.mode = i;
                changed();
            }
        for (int i = 0; i < THEMES; i++)
            if (ui_hit(px, py, i * 112, 152, 100, 80) || ui_hit(px, py, i * 34, 266, 24, 24)) {
                settings.theme = i;
                changed();
            }
    } else if (page == PAGE_POWER) {
        if (ui_hit(px, py, 0, 90, 150, 34))
            session_lock();
        if (ui_hit(px, py, 166, 90, 150, 34)) {
            wm_unlock();
            power_reboot();
        }
        if (ui_hit(px, py, 332, 90, 150, 34)) {
            wm_unlock();
            power_shutdown();
        }
    } else if (page == PAGE_SOUND && sound()->present) {
        if (ui_hit(px, py, 16, 138, 30, 26)) {
            settings.volume = settings.volume >= 10 ? settings.volume - 10 : 0;
            settings_apply();
        }
        if (ui_hit(px, py, pw - 124, 138, 30, 26)) {
            settings.volume = settings.volume <= 90 ? settings.volume + 10 : 100;
            settings_apply();
        }
        if (toggle_hit(px, py, 192, pw)) {
            settings.mute = !settings.mute;
            settings_apply();
        }
        if (ui_hit(px, py, 0, 264, 150, 34)) {
            const char *argv[] = { "play", "/usr/share/sounds/chime.wav" };
            process_spawn_as("/bin/play", 2, argv, (int)session_uid(), session_home());
            serial_write("settings: test sound\n");
        }
    } else if (page == PAGE_NOTIFICATIONS) {
        if (toggle_hit(px, py, 0, pw)) {
            settings.quiet = !settings.quiet;
            changed();
        }
    } else if (page == PAGE_ACCESSIBILITY) {
        if (toggle_hit(px, py, 0, pw)) {
            settings.mode = settings.mode == MODE_CONTRAST ? MODE_DARK : MODE_CONTRAST;
            changed();
        }
        if (toggle_hit(px, py, 66, pw)) {
            settings.large_pointer = !settings.large_pointer;
            changed();
        }
    } else if (page == PAGE_TIME) {
        if (ui_hit(px, py, 150, 106, 30, 28) && settings.tz_minutes > -12 * 60)
            settings.tz_minutes -= 60;
        if (ui_hit(px, py, 262, 106, 30, 28) && settings.tz_minutes < 14 * 60)
            settings.tz_minutes += 60;
    } else if (page == PAGE_LANGUAGE) {
        if (ui_hit(px, py, 0, 30, 300, 20))
            strcpy(settings.language, "en_US");
        if (ui_hit(px, py, 0, 130, 300, 20))
            strcpy(settings.keyboard, "us");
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
        if (toggle_hit(px, py, 156, pw)) {
            settings.autologin = !settings.autologin;
            notify(settings_save() == 0 ? (settings.autologin ? "Automatic sign-in is on" : "Automatic sign-in is off")
                                        : "Could not save settings");
        }
    }
    if (ui_hit(x, y, w->w - 110, w->h - 46, 90, 30) && savable())
        notify(settings_save() == 0 ? "Settings saved to /etc/config" : "Could not save settings");
}

struct window *settings_create(int x, int y) {
    struct window *w = wm_create("Settings", x, y, 720, 440);
    w->draw = settings_draw;
    w->click = settings_click;
    w->resizable = 0;
    return w;
}
