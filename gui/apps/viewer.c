#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/image.h>
#include <gui/session.h>
#include <gui/ui.h>
#include <drivers/input.h>
#include <drivers/serial.h>
#include <fs/vfs.h>
#include <lib/printf.h>
#include <lib/string.h>

#define BAR_H      44
#define MAX_IMAGES 64

static struct window *win;
static struct image img;
static char folder[PATH_MAX];
static char names[MAX_IMAGES][64];
static int count, current = -1, actual;
static char message[96];

static void scan_folder(void) {
    count = 0;
    struct dirent d;
    for (int i = 0; vfs_readdir(folder, i, &d) == 1 && count < MAX_IMAGES; i++)
        if (d.type == DT_FILE && image_is_supported(d.name))
            strncpy(names[count++], d.name, 63);
}

static void load_current(void) {
    image_free(&img);
    message[0] = 0;
    if (current < 0 || current >= count)
        return;
    char path[PATH_MAX], error[80];
    ksnprintf(path, sizeof path, "%s/%s", folder, names[current]);
    char line[PATH_MAX + 96];
    if (image_load(path, &img, error, sizeof error)) {
        ksnprintf(message, sizeof message, "%s: %s", names[current], error);
        ksnprintf(line, sizeof line, "viewer: cannot open %s: %s\n", path, error);
    } else {
        ksnprintf(line, sizeof line, "viewer: opened %s %dx%d\n", path, img.w, img.h);
    }
    serial_write(line);
    wm_dirty();
}

static void split(const char *path, char *dir, char *name) {
    const char *slash = path;
    for (const char *p = path; *p; p++)
        if (*p == '/')
            slash = p;
    uint64_t n = (uint64_t)(slash - path);
    memcpy(dir, path, n);
    dir[n ? n : 1] = 0;
    if (!n)
        dir[0] = '/';
    strncpy(name, slash + 1, 63);
    name[63] = 0;
}

void viewer_open(const char *path) {
    char name[64] = "";
    if (path) {
        split(path, folder, name);
    } else {
        ksnprintf(folder, sizeof folder, "%s/Pictures", session_home());
    }
    scan_folder();
    current = count ? 0 : -1;
    for (int i = 0; i < count; i++)
        if (strcmp(names[i], name) == 0)
            current = i;
    actual = 0;
    load_current();
    if (win)
        wm_show(win);
}

static void draw_image(struct surface *s, int x, int y, int w, int h) {
    int dw = img.w, dh = img.h;
    if (!actual && (dw > w || dh > h)) {
        if ((uint64_t)img.w * h > (uint64_t)img.h * w) {
            dw = w;
            dh = (int)((uint64_t)img.h * w / img.w);
        } else {
            dh = h;
            dw = (int)((uint64_t)img.w * h / img.h);
        }
    }
    if (dw < 1)
        dw = 1;
    if (dh < 1)
        dh = 1;
    int ox = x + (w - dw) / 2, oy = y + (h - dh) / 2;
    if (ox < x)
        ox = x;
    if (oy < y)
        oy = y;
    uint32_t bg = UI_BG;
    for (int ty = 0; ty < dh && oy + ty < y + h; ty++) {
        int py = oy + ty;
        if (py < s->cy0 || py >= s->cy1)
            continue;
        const uint32_t *src = img.px + (uint64_t)(ty * img.h / dh) * img.w;
        uint32_t *dst = s->px + (uint64_t)py * s->w;
        for (int tx = 0; tx < dw && ox + tx < x + w; tx++) {
            int px = ox + tx;
            if (px < s->cx0 || px >= s->cx1)
                continue;
            uint32_t c = src[tx * img.w / dw];
            uint32_t a = c >> 24;
            dst[px] = a == 255 ? (c & 0xFFFFFF) : gfx_mix(bg, c & 0xFFFFFF, (int)a);
        }
    }
}

static void viewer_draw(struct window *w, struct surface *s, int x, int y) {
    ui_background(s, x, y, w->w, w->h);
    int ih = w->h - BAR_H;
    gfx_fill(s, x, y, w->w, ih, gfx_mix(UI_BG, 0x000000, 60));
    if (img.px) {
        draw_image(s, x + 8, y + 8, w->w - 16, ih - 16);
    } else {
        const char *t = message[0] ? message : "No pictures yet. Press Print Screen to take a screenshot.";
        ui_text_fit(s, x + 20, y + ih / 2 - 8, w->w - 40, t, message[0] ? UI_BAD : UI_DIM);
    }
    int by = y + ih;
    gfx_fill(s, x, by, w->w, 1, UI_LINE);
    ui_button(s, x + 10, by + 8, 70, 28, "< Prev", 0);
    ui_button(s, x + 86, by + 8, 70, 28, "Next >", 0);
    ui_button(s, x + 162, by + 8, 70, 28, actual ? "Fit" : "100%", 0);
    char line[128];
    if (img.px)
        ksnprintf(line, sizeof line, "%s   %dx%d   %d of %d", names[current], img.w, img.h, current + 1, count);
    else
        ksnprintf(line, sizeof line, "%s", folder);
    ui_text_fit(s, x + 246, by + 14, w->w - 256, line, UI_DIM);
}

static void step(int d) {
    if (!count)
        return;
    current = (current + d + count) % count;
    load_current();
}

static void viewer_click(struct window *w, int x, int y) {
    int by = w->h - BAR_H;
    if (ui_hit(x, y, 10, by + 8, 70, 28))
        step(-1);
    else if (ui_hit(x, y, 86, by + 8, 70, 28))
        step(1);
    else if (ui_hit(x, y, 162, by + 8, 70, 28))
        actual = !actual;
}

static void viewer_key(struct window *w, int key) {
    (void)w;
    if (key == KEY_LEFT)
        step(-1);
    else if (key == KEY_RIGHT || key == ' ')
        step(1);
    else if (key == 'f')
        actual = !actual;
    wm_dirty();
}

void viewer_launch(void) {
    viewer_open(0);
}

struct window *viewer_create(int x, int y) {
    win = wm_create("Image Viewer", x, y, 760, 520);
    win->draw = viewer_draw;
    win->click = viewer_click;
    win->key = viewer_key;
    win->min_w = 420;
    win->min_h = 260;
    return win;
}
