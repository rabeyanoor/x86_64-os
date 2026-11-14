#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/session.h>
#include <gui/notification.h>
#include <gui/launcher.h>
#include <fs/vfs.h>
#include <fs/fat32.h>
#include <kernel/printk.h>
#include <drivers/serial.h>
#include <arch/power.h>
#include <mm/heap.h>
#include <lib/printf.h>
#include <lib/string.h>

#define LIST_X 190
#define ROW_H  52

struct option {
    const char *title;
    const char *hint;
};

static const struct option options[] = {
    { "Start Safe Mode", "Restart, then pick Safe Mode in the boot menu" },
    { "Check Filesystem", "Read every file and folder and report errors" },
    { "Export System Log", "Save the kernel log to your Documents folder" },
    { "Open Recovery Shell", "Terminal for advanced repairs (su for root)" },
    { "Reset Password", "Run passwd <user> as root in the shell" },
};
#define OPTIONS (int)(sizeof options / sizeof *options)

static char result[96];
static int armed = -1;

struct scan {
    int files, dirs, errors;
    uint64_t bytes;
};

static void walk(const char *path, struct scan *sc, int depth) {
    struct dirent d;
    char child[PATH_MAX];
    static char buf[1024];
    for (int i = 0; vfs_readdir(path, i, &d) == 1; i++) {
        ksnprintf(child, sizeof child, "%s%s%s", path, strcmp(path, "/") ? "/" : "", d.name);
        if (strcmp(child, "/proc") == 0 || strcmp(child, "/dev") == 0)
            continue;
        if (d.type == DT_DIR) {
            sc->dirs++;
            if (depth < 12)
                walk(child, sc, depth + 1);
        } else if (d.type == DT_FILE) {
            sc->files++;
            struct file *f = vfs_open(child, O_READ);
            if (!f) {
                sc->errors++;
                continue;
            }
            uint64_t got = 0;
            int64_t n;
            while ((n = vfs_read(f, buf, sizeof buf)) > 0)
                got += (uint64_t)n;
            vfs_close(f);
            sc->bytes += got;
            if (n < 0 || got != d.size)
                sc->errors++;
        }
    }
}

static void check_filesystem(void) {
    struct scan sc = { 0, 0, 0, 0 };
    walk("/", &sc, 0);
    ksnprintf(result, sizeof result, "%d files, %d folders, %lu KB read, %d error%s", sc.files, sc.dirs,
              sc.bytes / 1024, sc.errors, sc.errors == 1 ? "" : "s");
    char line[128];
    ksnprintf(line, sizeof line, "recovery: fsck %s\n", result);
    serial_write(line);
}

static void export_log(void) {
    char *text = kmalloc(16384);
    if (!text) {
        strcpy(result, "out of memory");
        return;
    }
    uint64_t n = klog_copy(text, 16384);
    char path[PATH_MAX];
    ksnprintf(path, sizeof path, "%s/Documents/system-log.txt", session_home());
    struct file *f;
    int r = vfs_open_as(path, O_CREATE | O_TRUNC | O_WRITE, session_uid(), &f);
    if (r == 0) {
        r = vfs_write(f, text, n) == (int64_t)n ? 0 : -EIO;
        vfs_close(f);
    }
    kfree(text);
    ksnprintf(result, sizeof result, r ? "could not write %s" : "saved %s", path);
    char line[128];
    ksnprintf(line, sizeof line, "recovery: %s\n", result);
    serial_write(line);
}

static void open_shell(void) {
    for (int i = 0; i < app_count(); i++)
        if (strcmp(app_get(i)->name, "Terminal") == 0)
            app_launch(i);
    strcpy(result, "Terminal opened. Type su to become root.");
}

static void shield(struct surface *s, int cx, int cy, uint32_t c) {
    gfx_round(s, cx - 40, cy - 46, 80, 60, 12, c, 255);
    ui_triangle(s, cx - 40, cy + 6, cx + 40, cy + 6, cx, cy + 52, c);
    for (int i = 0; i < 8; i++)
        gfx_fill(s, cx - 18 + i * 3, cy - 6 - i * 3, 6, 6, 0xFFFFFF);
    gfx_circle(s, cx + 8, cy - 26, 8, 0xFFFFFF);
    gfx_circle(s, cx + 8, cy - 26, 3, c);
}

static void recovery_draw(struct window *w, struct surface *s, int x, int y) {
    ui_background(s, x, y, w->w, w->h);
    shield(s, x + 92, y + 110, ui_accent());
    gfx_text(s, x + 30, y + 190, "Fix common", UI_DIM);
    gfx_text(s, x + 30, y + 208, "problems without", UI_DIM);
    gfx_text(s, x + 30, y + 226, "losing your files.", UI_DIM);
    ui_title(s, x + LIST_X, y + 18, "Recovery Options");
    for (int i = 0; i < OPTIONS; i++) {
        int ry = y + 48 + i * ROW_H;
        ui_card(s, x + LIST_X, ry, w->w - LIST_X - 20, ROW_H - 6);
        gfx_text(s, x + LIST_X + 14, ry + 6, options[i].title, armed == i ? UI_WARN : UI_TEXT);
        ui_text_fit(s, x + LIST_X + 14, ry + 24, w->w - LIST_X - 70, options[i].hint, UI_DIM);
        gfx_text(s, x + w->w - 44, ry + 14, ">", UI_DIM);
    }
    if (result[0])
        ui_text_fit(s, x + 20, y + w->h - 30, w->w - 40, result, UI_GOOD);
}

static void recovery_click(struct window *w, int x, int y) {
    for (int i = 0; i < OPTIONS; i++) {
        if (!ui_hit(x, y, LIST_X, 48 + i * ROW_H, w->w - LIST_X - 20, ROW_H - 6))
            continue;
        if (i == 0) {
            if (armed == 0)
                power_reboot();
            armed = 0;
            strcpy(result, "Click Start Safe Mode again to restart now.");
            return;
        }
        armed = -1;
        if (i == 1)
            check_filesystem();
        else if (i == 2)
            export_log();
        else if (i == 3)
            open_shell();
        else
            strcpy(result, "In the shell: su, then passwd <user>.");
    }
}

struct window *recovery_create(int x, int y) {
    struct window *w = wm_create("Recovery", x, y, 600, 340);
    w->draw = recovery_draw;
    w->click = recovery_click;
    w->resizable = 0;
    return w;
}
