#include <gui/desktop.h>
#include <arch/smp.h>
#include <gui/launcher.h>
#include <gui/icons.h>
#include <gui/settings.h>
#include <gui/window_manager.h>
#include <drivers/timer.h>
#include <mm/heap.h>
#include <gui/ui.h>
#include <gui/session.h>
#include <gui/taskbar.h>
#include <process/scheduler.h>
#include <fs/fat32.h>
#include <mm/pmm.h>
#include <lib/printf.h>
#include <lib/string.h>
#include <drivers/serial.h>

#define PANEL_W 250
#define PANEL_H 330

#define CELL_W 96
#define CELL_H 84
#define LEFT   12
#define TOP    (TOPBAR_H + 14)

struct scene {
    uint32_t sky_top, sky_mid, glow, far, mid, near, water;
};

static const struct scene scenes[THEMES] = {
    { 0x060A1E, 0x1C2466, 0x8A5CB8, 0x3A4C8E, 0x22306A, 0x0C1230, 0x0A1238 },
    { 0x04141A, 0x0E3A44, 0x3FB59A, 0x2A6A6A, 0x184848, 0x08201E, 0x062026 },
    { 0x120822, 0x3A1A60, 0xD8709A, 0x5A3C8C, 0x3A2468, 0x160C2C, 0x180C30 },
    { 0x040508, 0x10141E, 0x3C4660, 0x2A3040, 0x1A1E2A, 0x08090E, 0x0A0C12 },
};

static const struct scene day = { 0x4C86D6, 0x9CC4F0, 0xF4D6A6, 0x8EA2CC, 0x5A74A6, 0x26385E, 0x3A66A8 };

static struct surface wallpaper;
static int selected = -1;
static uint64_t last_click;
static int painted_theme = -1;
static uint32_t seed;

void desktop_init(int w, int h) {
    wallpaper.w = w;
    wallpaper.h = h;
    wallpaper.px = kmalloc((uint64_t)w * h * 4);
    gfx_noclip(&wallpaper);
}

static uint32_t rnd(void) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static uint32_t hash(int i, int layer) {
    uint32_t x = (uint32_t)i * 374761393u + (uint32_t)layer * 668265263u;
    x = (x ^ (x >> 13)) * 1274126177u;
    return x ^ (x >> 16);
}

static int noise(int x, int step, int amp, int layer) {
    int i = x / step, f = x % step;
    int a = (int)(hash(i, layer) % (uint32_t)(amp + 1));
    int b = (int)(hash(i + 1, layer) % (uint32_t)(amp + 1));
    int t = f * 256 / step;
    t = t * t * (768 - 2 * t) / 65536;
    return a + (b - a) * t / 256;
}

static int sharp(int v, int amp) {
    int d = v - amp / 2;
    return amp - 2 * (d < 0 ? -d : d);
}

static int ridge(int x, int layer, int height) {
    int big = height * 6 / 10, mid = height * 3 / 10;
    return noise(x + 4000, 300, big, layer) * 2 / 3 + sharp(noise(x + 4000, 110, big, layer + 3), big) / 2
         + sharp(noise(x + 4000, 37, mid, layer + 7), mid) / 3 + noise(x + 4000, 9, height / 25, layer + 13);
}

static uint32_t sky_at(const struct scene *sc, int y, int horizon) {
    int split = horizon * 55 / 100;
    if (y < split)
        return gfx_mix(sc->sky_top, sc->sky_mid, y * 255 / split);
    return gfx_mix(sc->sky_mid, sc->glow, (y - split) * 255 / (horizon - split));
}

static void paint_sky(struct surface *s, const struct scene *sc, int horizon) {
    for (int y = 0; y < horizon; y++)
        gfx_fill(s, 0, y, s->w, 1, sky_at(sc, y, horizon));
    if (sc == &day) {
        int sx = s->w * 74 / 100, sy = horizon * 34 / 100, glow = horizon / 3;
        for (int y = sy - glow; y < sy + glow; y++)
            for (int x = sx - glow; x < sx + glow; x++) {
                if (x < 0 || y < 0 || x >= s->w || y >= horizon)
                    continue;
                int dx = x - sx, dy = y - sy, d2 = dx * dx + dy * dy;
                if (d2 < glow * glow)
                    s->px[y * s->w + x] = gfx_mix(s->px[y * s->w + x], rgb(255, 244, 214), 110 - d2 * 110 / (glow * glow));
            }
        gfx_circle(s, sx, sy, 22, rgb(255, 248, 225));
        return;
    }
    seed = 0x9E3779B9u;
    int stars = s->w * horizon / 1400;
    for (int i = 0; i < stars; i++) {
        int x = (int)(rnd() % (uint32_t)s->w), y = (int)(rnd() % (uint32_t)(horizon * 3 / 4));
        int b = 120 + (int)(rnd() % 136);
        uint32_t c = gfx_mix(s->px[y * s->w + x], rgb(230, 235, 255), b);
        s->px[y * s->w + x] = c;
        if (rnd() % 9 == 0 && x + 1 < s->w && y + 1 < horizon) {
            s->px[y * s->w + x + 1] = c;
            s->px[(y + 1) * s->w + x] = c;
            s->px[(y + 1) * s->w + x + 1] = c;
        }
    }
    int mx = s->w * 74 / 100, my = horizon * 30 / 100, glow = horizon / 3;
    for (int y = my - glow; y < my + glow; y++)
        for (int x = mx - glow; x < mx + glow; x++) {
            if (x < 0 || y < 0 || x >= s->w || y >= horizon)
                continue;
            int dx = x - mx, dy = y - my, d2 = dx * dx + dy * dy;
            if (d2 >= glow * glow)
                continue;
            int a = 70 - d2 * 70 / (glow * glow);
            s->px[y * s->w + x] = gfx_mix(s->px[y * s->w + x], rgb(190, 200, 255), a);
        }
    gfx_circle(s, mx, my, 16, rgb(236, 238, 255));
    gfx_circle(s, mx + 5, my - 3, 14, gfx_mix(sky_at(sc, my, horizon), rgb(236, 238, 255), 60));
}

static void paint_range(struct surface *s, int horizon, int base, int height, int layer,
                        uint32_t top, uint32_t bottom, int snow) {
    for (int x = 0; x < s->w; x++) {
        int peak = base - ridge(x, layer, height);
        if (peak < 0)
            peak = 0;
        for (int y = peak; y < horizon; y++) {
            uint32_t c = gfx_mix(top, bottom, (y - peak) * 255 / (horizon - peak + 1));
            if (snow && peak < base - height * 55 / 100) {
                int line = base - height * 55 / 100 - peak;
                int depth = y - peak;
                if (depth < line / 2 + (int)(hash(x / 3, layer) % 4))
                    c = gfx_mix(c, rgb(225, 232, 255), 200 - depth * 160 / (line / 2 + 4));
            }
            s->px[y * s->w + x] = c;
        }
    }
}

static void paint_trees(struct surface *s, int horizon, uint32_t c) {
    seed = 0x51ED270Bu;
    for (int side = 0; side < 2; side++) {
        int x0 = side ? s->w * 82 / 100 : 0, x1 = side ? s->w : s->w * 16 / 100;
        for (int x = x0; x < x1; x += 7 + (int)(rnd() % 9)) {
            int h = 26 + (int)(rnd() % 46);
            if ((side == 0 && x > x1 - 60) || (side == 1 && x < x0 + 60))
                h = h * 2 / 3;
            for (int row = 0; row < h; row++) {
                int half = (row * 9 / h) + 1 - (row % 6 == 5);
                gfx_fill(s, x - half, horizon - h + row, half * 2 + 1, 1, c);
            }
        }
    }
}

static void paint_lake(struct surface *s, const struct scene *sc, int horizon) {
    for (int y = horizon; y < s->h; y++) {
        int src = 2 * horizon - y - 1;
        if (src < 0)
            src = 0;
        int depth = (y - horizon) * 255 / (s->h - horizon);
        int shift = (int)(hash(y, 99) % 5) - 2;
        for (int x = 0; x < s->w; x++) {
            int sx = x + shift;
            if (sx < 0) sx = 0;
            if (sx >= s->w) sx = s->w - 1;
            uint32_t c = gfx_mix(s->px[src * s->w + sx], sc->water, 110 + depth / 3);
            s->px[y * s->w + x] = c;
        }
        if (hash(y, 7) % 6 == 0) {
            int len = 40 + (int)(hash(y, 8) % 200), x = (int)(hash(y, 9) % (uint32_t)s->w);
            gfx_blend(s, x, y, len, 1, rgb(160, 170, 230), 40 - depth / 8);
        }
    }
}

static void paint_wallpaper(struct surface *s) {
    const struct scene *sc = settings.mode == MODE_LIGHT ? &day : &scenes[settings.theme];
    int horizon = s->h * 64 / 100;
    gfx_noclip(s);
    paint_sky(s, sc, horizon);
    paint_range(s, horizon, horizon - s->h / 14, s->h * 36 / 100, 1,
                gfx_mix(sc->far, rgb(200, 210, 255), 50), gfx_mix(sc->mid, sc->near, 80), 1);
    paint_range(s, horizon, horizon - s->h / 40, s->h * 16 / 100, 2, sc->mid, sc->near, 0);
    paint_range(s, horizon, horizon + 2, s->h * 5 / 100, 3, sc->near, sc->near, 0);
    paint_trees(s, horizon, gfx_mix(sc->near, 0, 120));
    paint_lake(s, sc, horizon);
}

static int desktop_apps(int *out, int max) {
    int n = 0;
    for (int i = 0; i < app_count() && n < max; i++)
        if (app_get(i)->flags & APP_DESKTOP)
            out[n++] = i;
    return n;
}

static int icons_per_column(void) {
    int n = (wallpaper.h - TASKBAR_H - TOP) / CELL_H;
    return n > 0 ? n : 1;
}

static void cell(int i, int *x, int *y) {
    *x = LEFT + (i / icons_per_column()) * CELL_W;
    *y = TOP + (i % icons_per_column()) * CELL_H;
}

void desktop_redraw(void) {
    if (!wallpaper.px)
        return;
    struct surface *s = &wallpaper;
    int key = settings.theme + settings.mode * THEMES;
    if (painted_theme != key)
        paint_wallpaper(s);
    painted_theme = key;
}

static int cpu_percent;
static uint64_t last_total, last_idle;

static void sample_cpu(void) {
    uint64_t busy, idle;
    cpu_totals(&busy, &idle);
    uint64_t total = busy + idle;
    uint64_t dt = total - last_total, di = idle - last_idle;
    if (dt >= 200 * (uint64_t)cpu_online_count()) {
        cpu_percent = (int)(100 - di * 100 / dt);
        last_total = total;
        last_idle = idle;
    }
}

static int panel_x(struct surface *s) { return s->w - PANEL_W - 16; }
static int panel_y(void) { return TOPBAR_H + 16; }

static const char *action_label(int i) {
    if (i == 0)
        return "Lock Screen";
    if (i == 1)
        return settings.mode == MODE_LIGHT ? "Dark Mode" : "Light Mode";
    return "Settings";
}

static void status_row(struct surface *s, int x, int y, const char *label, int percent) {
    char text[16];
    ksnprintf(text, sizeof text, "%d%%", percent);
    gfx_text(s, x, y, label, UI_GLASS_DIM);
    gfx_text(s, x + PANEL_W - 70, y, text, UI_GLASS_TEXT);
    ui_progress(s, x, y + 20, PANEL_W - 40, 6, percent);
}

static void draw_panel(struct surface *s) {
    int x = panel_x(s), y = panel_y();
    ui_glass(s, x, y, PANEL_W, PANEL_H, 16, 175);
    struct rtc_time t;
    int wd;
    clock_local(&t, &wd);
    static const char *const days[7] = { "Thursday", "Friday", "Saturday", "Sunday", "Monday", "Tuesday", "Wednesday" };
    static const char *const months[12] = { "January", "February", "March", "April", "May", "June", "July",
                                             "August", "September", "October", "November", "December" };
    char line[48];
    ksnprintf(line, sizeof line, "%02d:%02d", t.hour, t.minute);
    gfx_text_big(s, x + 20, y + 8, line, UI_GLASS_TEXT, 2);
    ksnprintf(line, sizeof line, "%s, %s %d", days[wd], months[t.month - 1], t.day);
    gfx_text(s, x + 20, y + 44, line, UI_GLASS_DIM);
    gfx_fill(s, x + 16, y + 68, PANEL_W - 32, 1, UI_GLASS_EDGE);
    gfx_text(s, x + 20, y + 78, "System Status", UI_GLASS_TEXT);
    sample_cpu();
    uint64_t total = pmm_total_pages(), freep = pmm_free_pages();
    int ram = total ? (int)((total - freep) * 100 / total) : 0;
    int disk = 0;
    if (fat_mounted() && fat_total_kb())
        disk = (int)((fat_total_kb() - fat_free_kb()) * 100 / fat_total_kb());
    status_row(s, x + 20, y + 102, "CPU", cpu_percent);
    status_row(s, x + 20, y + 136, "RAM", ram);
    status_row(s, x + 20, y + 170, fat_mounted() ? "Disk" : "Disk (none)", disk);
    gfx_fill(s, x + 16, y + 206, PANEL_W - 32, 1, UI_GLASS_EDGE);
    gfx_text(s, x + 20, y + 216, "Quick Actions", UI_GLASS_TEXT);
    for (int i = 0; i < 3; i++)
        ui_button(s, x + 20, y + 240 + i * 28, PANEL_W - 40, 24, action_label(i), 0);
}

static int panel_click(int x, int y) {
    int px = panel_x(&wallpaper), py = panel_y();
    if (!ui_hit(x, y, px, py, PANEL_W, PANEL_H))
        return 0;
    for (int i = 0; i < 3; i++)
        if (ui_hit(x, y, px + 20, py + 240 + i * 28, PANEL_W - 40, 24)) {
            if (i == 0) {
                session_lock();
            } else if (i == 1) {
                settings.mode = settings.mode == MODE_LIGHT ? MODE_DARK : MODE_LIGHT;
                settings_apply();
                settings_save();
                serial_write(settings.mode == MODE_LIGHT ? "desktop: light mode\n" : "desktop: dark mode\n");
            } else {
                app_open("Settings");
            }
        }
    return 1;
}

void desktop_draw(struct surface *back) {
    desktop_redraw();
    memcpy(back->px, wallpaper.px, (uint64_t)back->w * back->h * 4);
    int list[32];
    int n = desktop_apps(list, 32);
    for (int i = 0; i < n; i++) {
        const struct app *a = app_get(list[i]);
        int x, y;
        cell(i, &x, &y);
        if (i == selected) {
            gfx_round(back, x + 6, y, CELL_W - 12, CELL_H - 8, 10, theme_color(0), 110);
            gfx_round_frame(back, x + 6, y, CELL_W - 12, CELL_H - 8, 10, theme_color(0), 220);
        }
        const uint32_t *px = icon_find(a->icon);
        if (px)
            gfx_icon(back, x + (CELL_W - ICON_SIZE) / 2, y + 8, px, ICON_SIZE);
        int tw = gfx_text_width(a->name);
        gfx_text_shadow(back, x + (CELL_W - tw) / 2, y + 48, a->name, rgb(240, 244, 255));
    }
    draw_panel(back);
}

const struct surface *desktop_wallpaper(void) {
    desktop_redraw();
    return &wallpaper;
}

void desktop_draw_rows(struct surface *back, int y0, int y1) {
    desktop_redraw();
    memcpy(back->px + (uint64_t)y0 * back->w, wallpaper.px + (uint64_t)y0 * back->w,
           (uint64_t)back->w * (y1 - y0) * 4);
}

int desktop_click(int x, int y) {
    if (panel_click(x, y))
        return 1;
    int hit = -1, list[32];
    int n = desktop_apps(list, 32);
    for (int i = 0; i < n; i++) {
        int cx, cy;
        cell(i, &cx, &cy);
        if (x >= cx && x < cx + CELL_W && y >= cy && y < cy + CELL_H)
            hit = i;
    }
    uint64_t now = uptime_ms();
    int launch = hit >= 0 && hit == selected && now - last_click < 600;
    selected = hit;
    last_click = now;
    if (launch) {
        selected = -1;
        app_launch(list[hit]);
    }
    return hit >= 0;
}
