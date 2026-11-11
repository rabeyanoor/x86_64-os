#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/widgets.h>
#include <gui/settings.h>
#include <gui/desktop.h>
#include <gui/notification.h>
#include <process/scheduler.h>
#include <lib/printf.h>

static const char *policies[] = { "FCFS", "SJF", "Prio", "RR", "MLFQ" };

static void settings_draw(struct window *w, struct surface *s, int x, int y) {
    (void)w;
    char line[64];
    gfx_text(s, x + 12, y + 10, "Theme", rgb(30, 40, 60));
    for (int i = 0; i < THEMES; i++)
        widget_button(s, x + 110 + i * 72, y + 6, 66, 24, theme_name(i), rgb(235, 238, 244), i == settings.theme);
    gfx_text(s, x + 12, y + 46, "Time zone", rgb(30, 40, 60));
    widget_button(s, x + 110, y + 42, 28, 24, "-", rgb(235, 238, 244), 0);
    int tz = settings.tz_minutes / 60;
    ksnprintf(line, sizeof line, "UTC%s%d", tz < 0 ? "-" : "+", tz < 0 ? -tz : tz);
    gfx_text(s, x + 150, y + 46, line, rgb(20, 25, 35));
    widget_button(s, x + 222, y + 42, 28, 24, "+", rgb(235, 238, 244), 0);
    gfx_text(s, x + 12, y + 82, "Scheduler", rgb(30, 40, 60));
    for (int i = 0; i < 5; i++)
        widget_button(s, x + 110 + i * 58, y + 78, 52, 24, policies[i], rgb(235, 238, 244), i == settings.policy);
    gfx_text(s, x + 12, y + 118, "Quantum", rgb(30, 40, 60));
    widget_button(s, x + 110, y + 114, 28, 24, "-", rgb(235, 238, 244), 0);
    ksnprintf(line, sizeof line, "%d ms", settings.quantum_ms);
    gfx_text(s, x + 150, y + 118, line, rgb(20, 25, 35));
    widget_button(s, x + 222, y + 114, 28, 24, "+", rgb(235, 238, 244), 0);
    gfx_text(s, x + 12, y + 154, "Host name", rgb(30, 40, 60));
    gfx_text(s, x + 110, y + 154, settings.hostname, rgb(20, 25, 35));
    widget_button(s, x + 110, y + 184, 150, 26, "Save to /etc/config", rgb(200, 225, 200), 0);
}

static void settings_click(struct window *w, int x, int y) {
    (void)w;
    for (int i = 0; i < THEMES; i++)
        if (widget_inside(x, y, 110 + i * 72, 6, 66, 24)) {
            settings.theme = i;
            desktop_redraw();
        }
    if (widget_inside(x, y, 110, 42, 28, 24) && settings.tz_minutes > -12 * 60)
        settings.tz_minutes -= 60;
    if (widget_inside(x, y, 222, 42, 28, 24) && settings.tz_minutes < 14 * 60)
        settings.tz_minutes += 60;
    for (int i = 0; i < 5; i++)
        if (widget_inside(x, y, 110 + i * 58, 78, 52, 24)) {
            settings.policy = i;
            settings_apply();
            notify("Scheduler: %s", sched_policy_name(i));
        }
    if (widget_inside(x, y, 110, 114, 28, 24) && settings.quantum_ms > 1) {
        settings.quantum_ms = settings.quantum_ms > 10 ? settings.quantum_ms - 5 : settings.quantum_ms - 1;
        settings_apply();
    }
    if (widget_inside(x, y, 222, 114, 28, 24) && settings.quantum_ms < 200) {
        settings.quantum_ms = settings.quantum_ms >= 10 ? settings.quantum_ms + 5 : settings.quantum_ms + 1;
        settings_apply();
    }
    if (widget_inside(x, y, 110, 184, 150, 26))
        notify(settings_save() == 0 ? "Settings saved to /etc/config" : "Could not save settings");
}

struct window *settings_create(int x, int y) {
    struct window *w = wm_create("Settings", x, y, 410, 220);
    w->draw = settings_draw;
    w->click = settings_click;
    w->resizable = 0;
    return w;
}
