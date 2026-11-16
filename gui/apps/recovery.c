#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/session.h>
#include <gui/notification.h>
#include <gui/launcher.h>
#include <fs/vfs.h>
#include <process/process.h>
#include <fs/fat32.h>
#include <kernel/printk.h>
#include <drivers/serial.h>
#include <arch/power.h>
#include <mm/heap.h>
#include <lib/printf.h>
#include <lib/string.h>

#define LIST_X 190
#define ROW_H  46

struct option {
    const char *title;
    const char *hint;
};

enum { O_SAFE, O_BOOT, O_FSCK, O_ROLLBACK, O_PASSWORD, O_SHELL, O_LOG };

static const struct option options[] = {
    { "Start Safe Mode", "Restart, then pick Safe Mode in the boot menu" },
    { "Repair Boot Loader", "Rewrite the boot menu and restore boot files" },
    { "Check Filesystem", "Read every file and folder and report errors" },
    { "Roll Back Update", "Return upgraded packages to their earlier version" },
    { "Reset Password", "Run passwd <user> as root in the shell" },
    { "Open Recovery Shell", "Terminal for advanced repairs (su for root)" },
    { "Export System Log", "Save the kernel log to your Documents folder" },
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

static int rollback_pid;

static int kept_versions(void) {
    struct dirent d;
    int n = 0;
    for (int i = 0; vfs_readdir("/usr/local/share/pkg/rollback", i, &d) == 1; i++) {
        uint64_t len = strlen(d.name);
        n += d.type == DT_FILE && len > 5 && strcmp(d.name + len - 5, ".list") == 0;
    }
    return n;
}

static void rollback_check(void) {
    if (!rollback_pid)
        return;
    struct process *p = process_find(rollback_pid);
    if (p && !p->exited)
        return;
    rollback_pid = 0;
    int left = kept_versions();
    ksnprintf(result, sizeof result, left ? "Roll back failed for %d package(s)" : "Packages rolled back", left);
    char line[128];
    ksnprintf(line, sizeof line, "recovery: rollback %s\n", left ? "failed" : "done");
    serial_write(line);
}

static void roll_back(void) {
    int n = kept_versions();
    if (!n) {
        strcpy(result, "No earlier package versions are kept.");
        serial_write("recovery: rollback nothing\n");
        return;
    }
    const char *argv[] = { "xpm", "rollback" };
    rollback_pid = process_spawn_as("/bin/xpm", 2, argv, (int)session_uid(), session_home());
    ksnprintf(result, sizeof result, rollback_pid > 0 ? "Rolling back %d package(s)..." : "Could not start xpm", n);
    if (rollback_pid < 0)
        rollback_pid = 0;
}

static void open_shell(void) {
    for (int i = 0; i < app_count(); i++)
        if (strcmp(app_get(i)->name, "Terminal") == 0)
            app_launch(i);
    strcpy(result, "Terminal opened. Type su to become root.");
}

static int has_failure(const char *text) {
    for (const char *p = text; *p; p++)
        if (strncmp(p, "fail", 4) == 0 || strncmp(p, "could not", 9) == 0)
            return 1;
    return 0;
}

static void recovery_draw(struct window *w, struct surface *s, int x, int y) {
    rollback_check();
    ui_background(s, x, y, w->w, w->h);
    ui_shield(s, x + 92, y + 110, 80, ui_accent());
    for (int i = 0; i < 8; i++)
        gfx_fill(s, x + 74 + i * 3, y + 104 - i * 3, 6, 6, 0xFFFFFF);
    gfx_circle(s, x + 100, y + 84, 8, 0xFFFFFF);
    gfx_circle(s, x + 100, y + 84, 3, ui_accent());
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
        ui_text_fit(s, x + 20, y + w->h - 26, w->w - 40, result, has_failure(result) ? UI_BAD : UI_GOOD);
}

static void recovery_click(struct window *w, int x, int y) {
    for (int i = 0; i < OPTIONS; i++) {
        if (!ui_hit(x, y, LIST_X, 48 + i * ROW_H, w->w - LIST_X - 20, ROW_H - 6))
            continue;
        if (i == O_SAFE || i == O_BOOT) {
            if (armed == i) {
                armed = -1;
                if (i == O_SAFE)
                    power_reboot();
                char msg[96];
                int r = installer_repair_boot(msg, sizeof msg);
                ksnprintf(result, sizeof result, r ? "Boot repair failed: %s" : "Boot repair: %s", msg);
                char line[128];
                ksnprintf(line, sizeof line, "recovery: boot %s\n", msg);
                serial_write(line);
                return;
            }
            armed = i;
            strcpy(result, i == O_SAFE ? "Click Start Safe Mode again to restart now."
                                       : "Click Repair Boot Loader again to rewrite the boot files.");
            return;
        }
        armed = -1;
        if (i == O_FSCK)
            check_filesystem();
        else if (i == O_LOG)
            export_log();
        else if (i == O_ROLLBACK)
            roll_back();
        else if (i == O_SHELL)
            open_shell();
        else
            strcpy(result, "In the shell: su, then passwd <user>.");
    }
}

struct window *recovery_create(int x, int y) {
    struct window *w = wm_create("Recovery", x, y, 620, 400);
    w->draw = recovery_draw;
    w->click = recovery_click;
    w->resizable = 0;
    return w;
}
