#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/settings.h>
#include <gui/notification.h>
#include <arch/cpu.h>
#include <fs/vfs.h>
#include <net/net.h>
#include <drivers/serial.h>
#include <lib/printf.h>
#include <lib/string.h>

#define LIST_X 196
#define ROW_H  38

enum { ON, OFF, NOT_YET };

struct check {
    const char *name;
    char detail[64];
    int state;
    int toggle;
};

#define CHECKS 10

static struct check checks[CHECKS];
static int accounts, no_password;

static void scan_accounts(void) {
    static char buf[4096];
    accounts = no_password = 0;
    struct file *f = vfs_open("/etc/shadow", O_READ);
    if (!f)
        return;
    int64_t n = vfs_read(f, buf, sizeof buf - 1);
    vfs_close(f);
    buf[n > 0 ? n : 0] = 0;
    for (char *line = buf; *line; ) {
        char *colon = line;
        while (*colon && *colon != ':' && *colon != '\n')
            colon++;
        if (*colon == ':' && colon != line) {
            accounts++;
            if (colon[1] == ':' || colon[1] == '\n' || colon[1] == 0)
                no_password++;
        }
        while (*line && *line != '\n')
            line++;
        if (*line)
            line++;
    }
}

static void set(int i, const char *name, int state, int toggle, const char *detail) {
    checks[i].name = name;
    checks[i].state = state;
    checks[i].toggle = toggle;
    strncpy(checks[i].detail, detail, sizeof checks[i].detail - 1);
}

static int core_ok(void) {
    for (int i = 0; i < 5; i++)
        if (checks[i].state == OFF)
            return 0;
    return 1;
}

static void evaluate(void) {
    struct cpu_protection p;
    cpu_protection(&p);
    scan_accounts();
    char line[64];
    set(0, "Process isolation", ON, 0, "apps run in ring 3 with their own address space");
    set(1, "No-execute memory", p.nx ? ON : OFF, 0, p.nx ? "data pages cannot run as code" : "CPU has no NX");
    set(2, "Kernel write protection", p.write_protect ? ON : OFF, 0, "kernel code is read-only");
    set(3, "Execution prevention", p.smep ? ON : NOT_YET, 0,
        p.smep ? "SMEP: kernel never runs user code" : "SMEP is not available on this CPU");
    set(4, "Stack protector", p.stack_protector ? ON : OFF, 0, "stack overflows stop the program");
    if (no_password)
        ksnprintf(line, sizeof line, "%d of %d accounts have no password", no_password, accounts);
    else
        ksnprintf(line, sizeof line, "%d accounts, salted SHA-256", accounts);
    set(5, "Password protection", no_password ? OFF : ON, 0, line);
    ksnprintf(line, sizeof line, settings.firewall ? "blocking incoming, %lu dropped" : "incoming connections allowed",
              net_blocked);
    set(6, "Firewall", settings.firewall ? ON : OFF, 1, line);
    struct dirent st;
    int index = vfs_stat("/var/pkg/INDEX", &st) == 0;
    set(7, "Verified packages", index ? ON : OFF, 0, index ? "xpm checks SHA-256 sums" : "no package index found");
    set(8, "Automatic update check", settings.autoupdate ? ON : OFF, 1, "checks for updates after sign-in");
    set(9, "Secure Boot", NOT_YET, 0, "not supported yet");
}

static void shield(struct surface *s, int cx, int cy, uint32_t c) {
    ui_shield(s, cx, cy, 90, c);
    gfx_round(s, cx - 16, cy - 8, 32, 26, 5, 0xFFFFFF, 255);
    ui_arc(s, cx, cy - 10, 12, 4, 270, 360, 0xFFFFFF);
    ui_arc(s, cx, cy - 10, 12, 4, 0, 90, 0xFFFFFF);
    gfx_circle(s, cx, cy + 4, 4, c);
}

static void security_draw(struct window *w, struct surface *s, int x, int y) {
    evaluate();
    ui_background(s, x, y, w->w, w->h);
    int ok = core_ok();
    shield(s, x + 96, y + 100, ok ? ui_accent() : UI_WARN);
    int weak = no_password || !settings.firewall;
    const char *head = !ok ? "Needs attention" : weak ? "Protected, with advice" : "Protected";
    ui_title(s, x + 96 - gfx_text_width(head) / 2, y + 170, head);
    const char *sub = !ok ? "A core protection is off." : weak ? "See the orange items." : "Everything is on.";
    gfx_text(s, x + 96 - gfx_text_width(sub) / 2, y + 192, sub, UI_DIM);
    ui_button(s, x + 26, y + w->h - 50, 140, 30, "Save", 1);
    ui_title(s, x + LIST_X, y + 16, "Security & Privacy");
    for (int i = 0; i < CHECKS; i++) {
        int ry = y + 46 + i * ROW_H;
        struct check *c = &checks[i];
        if (c->state == ON)
            ui_check(s, x + LIST_X + 8, ry + 10, 8, UI_GOOD);
        else
            gfx_circle(s, x + LIST_X + 8, ry + 10, 8, c->state == OFF ? UI_WARN : UI_MUTED);
        gfx_text(s, x + LIST_X + 24, ry + 2, c->name, c->state == NOT_YET ? UI_DIM : UI_TEXT);
        ui_text_fit(s, x + LIST_X + 24, ry + 18, w->w - LIST_X - 90, c->detail, UI_DIM);
        if (c->toggle)
            ui_toggle(s, x + w->w - 60, ry + 6, c->state == ON);
    }
}

static void security_click(struct window *w, int x, int y) {
    for (int i = 0; i < CHECKS; i++) {
        if (!checks[i].toggle || !ui_hit(x, y, w->w - 64, 46 + i * ROW_H, 48, 30))
            continue;
        if (i == 6) {
            settings.firewall = !settings.firewall;
            settings_apply();
            notify(settings.firewall ? "Firewall on: incoming connections blocked" : "Firewall off");
        } else if (i == 8) {
            settings.autoupdate = !settings.autoupdate;
        }
        char line[64];
        ksnprintf(line, sizeof line, "security: firewall %s autoupdate %s\n", settings.firewall ? "on" : "off",
                  settings.autoupdate ? "on" : "off");
        serial_write(line);
    }
    if (ui_hit(x, y, 26, w->h - 50, 140, 30))
        notify(settings_save() == 0 ? "Settings saved to /etc/config" : "Could not save settings");
}

struct window *security_create(int x, int y) {
    struct window *w = wm_create("Security", x, y, 660, 446);
    w->draw = security_draw;
    w->click = security_click;
    w->resizable = 0;
    return w;
}
