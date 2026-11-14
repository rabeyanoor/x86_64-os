#include <gui/notification.h>
#include <gui/window_manager.h>
#include <drivers/timer.h>
#include <drivers/serial.h>
#include <lib/printf.h>
#include <lib/string.h>
#include <arch/io.h>

#define MAX_NOTES 4
#define SHOW_MS   4000

struct note {
    char text[64];
    uint64_t until;
};

static struct note notes[MAX_NOTES];
static int shown;

void notify(const char *fmt, ...) {
    char text[64];
    va_list ap;
    va_start(ap, fmt);
    kvsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    uint64_t flags = irq_save();
    int slot = 0;
    for (int i = 0; i < MAX_NOTES; i++)
        if (notes[i].until < notes[slot].until)
            slot = i;
    strcpy(notes[slot].text, text);
    notes[slot].until = uptime_ms() + SHOW_MS;
    irq_restore(flags);
    serial_write("notify: ");
    serial_write(text);
    serial_write("\n");
    wm_dirty();
}

int notification_tick(void) {
    uint64_t now = uptime_ms();
    int n = 0;
    for (int i = 0; i < MAX_NOTES; i++)
        if (notes[i].until > now)
            n++;
    int changed = n != shown;
    shown = n;
    return changed;
}

void notification_draw(struct surface *back) {
    uint64_t now = uptime_ms();
    int y = TOPBAR_H + 12;
    for (int i = 0; i < MAX_NOTES; i++) {
        if (notes[i].until <= now)
            continue;
        int w = 8 * (int)strlen(notes[i].text) + 40;
        int x = (back->w - w) / 2;
        gfx_round(back, x + 3, y + 4, w, 36, 10, rgb(0, 0, 0), 70);
        gfx_round(back, x, y, w, 36, 10, rgb(16, 24, 52), 235);
        gfx_round_frame(back, x, y, w, 36, 10, rgb(110, 140, 230), 160);
        gfx_circle(back, x + 16, y + 18, 5, rgb(90, 170, 255));
        gfx_text(back, x + 30, y + 10, notes[i].text, rgb(236, 241, 255));
        y += 44;
    }
}
