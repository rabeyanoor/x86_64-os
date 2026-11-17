#include <gui/apps.h>
#include <arch/smp.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <process/scheduler.h>
#include <process/process.h>
#include <drivers/timer.h>
#include <drivers/serial.h>
#include <fs/fat32.h>
#include <fs/vfs.h>
#include <mm/pmm.h>
#include <net/net.h>
#include <lib/printf.h>
#include <lib/string.h>

#define HISTORY 60

struct perf {
    uint64_t sampled, total0, idle0, rx0, tx0, switches0;
    int cpu, ram, disk;
    uint64_t rx_rate[HISTORY], tx_rate[HISTORY];
    uint64_t switch_rate;
    int head, filled;
};

static struct perf perf;

static void sample(void) {
    uint64_t now = uptime_ms();
    if (perf.sampled && now - perf.sampled < 1000)
        return;
    struct sched_stats st;
    sched_get_stats(&st);
    uint64_t span = perf.sampled ? now - perf.sampled : 0;
    uint64_t busy, idle;
    cpu_totals(&busy, &idle);
    uint64_t dt = busy + idle - perf.total0, di = idle - perf.idle0;
    perf.cpu = dt ? (int)(100 - di * 100 / dt) : 0;
    uint64_t total = pmm_total_pages(), freep = pmm_free_pages();
    perf.ram = total ? (int)((total - freep) * 100 / total) : 0;
    perf.disk = fat_mounted() && fat_total_kb() ? (int)((fat_total_kb() - fat_free_kb()) * 100 / fat_total_kb()) : 0;
    if (span) {
        perf.rx_rate[perf.head] = (net_cfg.rx_bytes - perf.rx0) * 1000 / span;
        perf.tx_rate[perf.head] = (net_cfg.tx_bytes - perf.tx0) * 1000 / span;
        perf.switch_rate = (st.switches - perf.switches0) * 1000 / span;
        perf.head = (perf.head + 1) % HISTORY;
        if (perf.filled < HISTORY)
            perf.filled++;
    }
    perf.total0 = busy + idle;
    perf.idle0 = idle;
    perf.rx0 = net_cfg.rx_bytes;
    perf.tx0 = net_cfg.tx_bytes;
    perf.switches0 = st.switches;
    if (!perf.sampled) {
        char line[64];
        ksnprintf(line, sizeof line, "performance: sampling cpu %d%% ram %d%%\n", perf.cpu, perf.ram);
        serial_write(line);
    }
    perf.sampled = now;
}

static void rate_text(char *out, int size, uint64_t bps) {
    if (bps >= 1024 * 1024)
        ksnprintf(out, size, "%lu.%lu MB/s", bps / (1024 * 1024), bps * 10 / (1024 * 1024) % 10);
    else if (bps >= 1024)
        ksnprintf(out, size, "%lu KB/s", bps / 1024);
    else
        ksnprintf(out, size, "%lu B/s", bps);
}

static void graph(struct surface *s, int x, int y, int w, int h, const uint64_t *data, uint64_t max, uint32_t c) {
    if (!max)
        max = 1;
    int prev_y = -1;
    for (int i = 0; i < perf.filled; i++) {
        int idx = (perf.head - perf.filled + i + HISTORY) % HISTORY;
        uint64_t v = data[idx] > max ? max : data[idx];
        int px = x + w - (perf.filled - i) * w / HISTORY;
        int py = y + h - 1 - (int)(v * (uint64_t)(h - 2) / max);
        gfx_blend(s, px, py, w / HISTORY + 1, y + h - py, c, 60);
        if (prev_y >= 0) {
            int a = prev_y < py ? prev_y : py, b = prev_y < py ? py : prev_y;
            gfx_fill(s, px, a, 2, b - a + 1, c);
        }
        gfx_fill(s, px, py, w / HISTORY + 1, 2, c);
        prev_y = py;
    }
}

static void performance_draw(struct window *w, struct surface *s, int x, int y) {
    sample();
    ui_background(s, x, y, w->w, w->h);
    int cw = (w->w - 60) / 3;
    static const char *const labels[] = { "CPU", "Memory", "Disk" };
    static const uint32_t colors[] = { 0x5AB4F0, 0xA06EE6, 0x4FC98A };
    int values[] = { perf.cpu, perf.ram, perf.disk };
    for (int i = 0; i < 3; i++) {
        int cx = x + 20 + i * (cw + 10);
        ui_card(s, cx, y + 16, cw, 150);
        ui_gauge(s, cx + cw / 2, y + 78, 46, values[i], colors[i], labels[i]);
    }
    char line[96], a[32], b[32];
    uint64_t total_mb = pmm_total_pages() * PAGE_SIZE / (1024 * 1024);
    uint64_t used_mb = (pmm_total_pages() - pmm_free_pages()) * PAGE_SIZE / (1024 * 1024);
    int gy = y + 180, gw = w->w - 40;
    ui_card(s, x + 20, gy, gw, 132);
    gfx_text(s, x + 34, gy + 10, "Network", UI_TEXT);
    rate_text(a, sizeof a, perf.filled ? perf.rx_rate[(perf.head + HISTORY - 1) % HISTORY] : 0);
    rate_text(b, sizeof b, perf.filled ? perf.tx_rate[(perf.head + HISTORY - 1) % HISTORY] : 0);
    ksnprintf(line, sizeof line, "Down %s   Up %s", a, b);
    gfx_text(s, x + gw - gfx_text_width(line) + 6, gy + 10, line, UI_DIM);
    uint64_t max = 1024;
    for (int i = 0; i < HISTORY; i++) {
        if (perf.rx_rate[i] > max)
            max = perf.rx_rate[i];
        if (perf.tx_rate[i] > max)
            max = perf.tx_rate[i];
    }
    int px = x + 34, py = gy + 34, pw = gw - 28, ph = 84;
    gfx_fill(s, px, py, pw, ph, UI_SIDE);
    for (int i = 1; i < 4; i++)
        gfx_fill(s, px, py + i * ph / 4, pw, 1, UI_LINE);
    graph(s, px, py, pw, ph, perf.rx_rate, max, 0x5AB4F0);
    graph(s, px, py, pw, ph, perf.tx_rate, max, 0xF0B43C);
    int fy = gy + 146;
    uint64_t up = uptime_ms() / 1000;
    ksnprintf(line, sizeof line, "RAM %lu/%lu MB   Processes %d   Switches %lu/s   Up %lu:%02lu:%02lu",
              used_mb, total_mb, process_count(), perf.switch_rate, up / 3600, up / 60 % 60, up % 60);
    ui_text_fit(s, x + 20, fy, w->w - 40, line, UI_DIM);
}

struct window *performance_create(int x, int y) {
    struct window *w = wm_create("Performance", x, y, 640, 350);
    w->draw = performance_draw;
    w->resizable = 0;
    return w;
}
