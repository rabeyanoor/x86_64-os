#include <gui/session.h>
#include <gui/desktop.h>
#include <gui/settings.h>
#include <gui/notification.h>
#include <gui/window_manager.h>
#include <gui/taskbar.h>
#include <gui/apps.h>
#include <gui/ui.h>
#include <fs/vfs.h>
#include <drivers/rtc.h>
#include <drivers/serial.h>
#include <drivers/timer.h>
#include <arch/power.h>
#include <lib/printf.h>
#include <lib/string.h>
#include "sha256.h"

#define MAX_USERS 8
#define CARD_W    380
#define CARD_H    400
#define FIELD_W   280

struct account {
    char name[32];
    char full[48];
    char home[64];
    uint32_t uid;
};

static struct account users[MAX_USERS];
static int user_count, chosen;
static int locked = 1;
static struct account current;
static char typed[SHA256_INPUT_MAX];
static int typed_len;
static char message[64];
static int failures;
static uint64_t blocked_until;

static int read_all(const char *path, char *buf, int size) {
    struct file *f = vfs_open(path, O_READ);
    if (!f)
        return -1;
    int n = 0;
    int64_t r;
    while (n < size - 1 && (r = vfs_read(f, buf + n, size - 1 - n)) > 0)
        n += (int)r;
    vfs_close(f);
    buf[n] = 0;
    return n;
}

static int split(char *line, char sep, char **fields, int max) {
    int n = 0;
    fields[n++] = line;
    for (char *p = line; *p && n < max; p++)
        if (*p == sep) {
            *p = 0;
            fields[n++] = p + 1;
        }
    return n;
}

static uint32_t to_uint(const char *s) {
    uint32_t v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (uint32_t)(*s++ - '0');
    return v;
}

static void load_users(void) {
    static char buf[4096];
    user_count = 0;
    if (read_all("/etc/passwd", buf, sizeof buf) < 0)
        return;
    char *line = buf;
    while (*line && user_count < MAX_USERS) {
        char *end = line;
        while (*end && *end != '\n')
            end++;
        int last = *end == 0;
        *end = 0;
        char *f[7];
        if (split(line, ':', f, 7) == 7 && to_uint(f[2]) >= UID_USER) {
            struct account *a = &users[user_count++];
            strncpy(a->name, f[0], sizeof a->name - 1);
            strncpy(a->full, f[4][0] ? f[4] : f[0], sizeof a->full - 1);
            strncpy(a->home, f[5], sizeof a->home - 1);
            a->uid = to_uint(f[2]);
        }
        if (last)
            break;
        line = end + 1;
    }
}

static int shadow_hash(const char *name, char *out, int size) {
    static char buf[4096];
    if (read_all("/etc/shadow", buf, sizeof buf) < 0)
        return -1;
    char *line = buf;
    while (*line) {
        char *end = line;
        while (*end && *end != '\n')
            end++;
        int last = *end == 0;
        *end = 0;
        char *f[3];
        int n = split(line, ':', f, 3);
        if (n >= 2 && strcmp(f[0], name) == 0) {
            strncpy(out, f[1], size - 1);
            out[size - 1] = 0;
            return 0;
        }
        if (last)
            break;
        line = end + 1;
    }
    return -1;
}

static int password_ok(const char *name, const char *pass) {
    char hash[128];
    if (shadow_hash(name, hash, sizeof hash) < 0)
        return 0;
    if (hash[0] == 0)
        return 1;
    if (strncmp(hash, "$5$", 3) != 0)
        return 0;
    char *salt = hash + 3, *dollar = salt;
    while (*dollar && *dollar != '$')
        dollar++;
    if (*dollar != '$')
        return 0;
    *dollar = 0;
    char digest[65];
    sha256_derive(salt, pass, digest);
    return strcmp(digest, dollar + 1) == 0;
}

static void say(const char *line) {
    serial_write(line);
    serial_write("\n");
}

static void sign_in(int automatic);

void session_init(void) {
    load_users();
    if (user_count == 0) {
        strcpy(users[0].name, "root");
        strcpy(users[0].full, "Administrator");
        strcpy(users[0].home, "/root");
        users[0].uid = UID_ROOT;
        user_count = 1;
    }
    current = users[0];
    for (int i = 0; i < user_count; i++)
        if (users[i].uid != UID_ROOT && (settings.autologin || password_ok(users[i].name, ""))) {
            chosen = i;
            typed_len = 0;
            typed[0] = 0;
            sign_in(1);
            return;
        }
    session_lock();
}

int session_locked(void) {
    return locked;
}

void session_lock(void) {
    load_users();
    chosen = 0;
    for (int i = 0; i < user_count; i++)
        if (strcmp(users[i].name, current.name) == 0)
            chosen = i;
    typed_len = 0;
    typed[0] = 0;
    message[0] = 0;
    locked = 1;
    say("login: greeter ready");
    wm_dirty();
}

uint32_t session_uid(void) {
    return current.uid;
}

const char *session_name(void) {
    return current.name;
}

const char *session_home(void) {
    return current.home;
}

static void sign_in(int automatic) {
    if (uptime_ms() < blocked_until)
        return;
    struct account *a = &users[chosen];
    char line[96];
    if (automatic || password_ok(a->name, typed)) {
        current = *a;
        locked = 0;
        failures = 0;
        message[0] = 0;
        ksnprintf(line, sizeof line, "session: %s signed in", a->name);
        say(line);
        notify("Welcome, %s", a->full);
        if (settings.autoupdate)
            updates_check_now();
    } else {
        failures++;
        if (failures >= 3)
            blocked_until = uptime_ms() + 3000;
        strcpy(message, failures >= 3 ? "Too many attempts. Wait a moment." : "Wrong password. Try again.");
        ksnprintf(line, sizeof line, "session: sign-in failed for %s", a->name);
        say(line);
    }
    typed_len = 0;
    typed[0] = 0;
    wm_dirty();
}

void login_key(int key) {
    if (key == '\n' || key == '\r') {
        sign_in(0);
    } else if (key == '\b') {
        if (typed_len > 0)
            typed[--typed_len] = 0;
    } else if (key == 0x102 && user_count > 1) {
        chosen = (chosen + user_count - 1) % user_count;
    } else if (key == 0x103 && user_count > 1) {
        chosen = (chosen + 1) % user_count;
    } else if (key >= 32 && key < 127 && typed_len < (int)sizeof typed - 1) {
        typed[typed_len++] = (char)key;
        typed[typed_len] = 0;
    }
    wm_dirty();
}

static int card_x(struct surface *s) { return (s->w - CARD_W) / 2; }
static int card_y(struct surface *s) { return (s->h - CARD_H) / 2 - 10; }

static int inside(int x, int y, int bx, int by, int bw, int bh) {
    return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

static void centered(struct surface *s, int y, const char *text, uint32_t c) {
    gfx_text(s, (s->w - gfx_text_width(text)) / 2, y, text, c);
}

static void bottom_button(struct surface *s, int x, int y, const char *label, int hot, uint32_t dot) {
    int w = gfx_text_width(label) + 44;
    if (hot)
        gfx_round(s, x, y, w, 32, 10, rgb(120, 150, 230), 70);
    gfx_circle(s, x + 16, y + 16, 6, dot);
    gfx_text(s, x + 30, y + 8, label, rgb(225, 232, 255));
}

#define FIELD_Y  (cy + 240)
#define BUTTON_Y (cy + 290)
#define POWER_Y  (s->h - 70)

void login_draw(struct surface *s, int mx, int my) {
    desktop_draw_rows(s, 0, s->h);
    gfx_blend(s, 0, 0, s->w, s->h, rgb(4, 6, 20), 90);
    struct rtc_time t;
    int wd;
    clock_local(&t, &wd);
    char clock[16];
    ksnprintf(clock, sizeof clock, "%02d:%02d", t.hour, t.minute);
    gfx_text(s, s->w - gfx_text_width(clock) - 20, 10, clock, rgb(235, 240, 255));
    int cx = card_x(s), cy = card_y(s);
    gfx_round(s, cx + 6, cy + 10, CARD_W, CARD_H, 22, rgb(0, 0, 0), 70);
    gfx_round(s, cx, cy, CARD_W, CARD_H, 22, rgb(12, 18, 44), 200);
    gfx_round_frame(s, cx, cy, CARD_W, CARD_H, 22, rgb(120, 150, 240), 150);
    gfx_star(s, s->w / 2, cy + 46, 26, rgb(255, 240, 160), rgb(240, 150, 40));
    centered(s, cy + 84, "Welcome to x86_64-os", rgb(240, 244, 255));
    int ax = s->w / 2, ay = cy + 150;
    gfx_circle(s, ax, ay, 36, theme_color(1));
    gfx_circle(s, ax, ay, 34, theme_color(0));
    gfx_circle(s, ax, ay - 10, 12, rgb(235, 240, 255));
    gfx_round(s, ax - 20, ay + 6, 40, 20, 10, rgb(235, 240, 255), 255);
    struct account *a = &users[chosen];
    centered(s, cy + 190, a->full, rgb(240, 244, 255));
    centered(s, cy + 208, a->name, rgb(140, 155, 200));
    if (user_count > 1) {
        gfx_text(s, cx + 30, cy + 194, "<", rgb(150, 170, 230));
        gfx_text(s, cx + CARD_W - 38, cy + 194, ">", rgb(150, 170, 230));
    }
    int fx = (s->w - FIELD_W) / 2;
    gfx_round(s, fx, FIELD_Y, FIELD_W, 36, 10, rgb(8, 12, 30), 220);
    gfx_round_frame(s, fx, FIELD_Y, FIELD_W, 36, 10, theme_color(0), 220);
    if (typed_len == 0) {
        gfx_text(s, fx + 14, FIELD_Y + 10, "Enter password", rgb(110, 125, 170));
    } else {
        for (int i = 0; i < typed_len && i < 24; i++)
            gfx_circle(s, fx + 20 + i * 11, FIELD_Y + 18, 3, rgb(235, 240, 255));
    }
    gfx_fill(s, fx + 16 + (typed_len < 24 ? typed_len : 24) * 11, FIELD_Y + 9, 2, 18, rgb(120, 170, 255));
    int hot = inside(mx, my, fx, BUTTON_Y, FIELD_W, 36);
    gfx_round(s, fx, BUTTON_Y, FIELD_W, 36, 10, hot ? theme_color(0) : theme_color(1), 255);
    centered(s, BUTTON_Y + 10, "Sign In", rgb(255, 255, 255));
    if (message[0])
        centered(s, BUTTON_Y + 50, message, rgb(255, 140, 150));
    int bx = s->w / 2 - 150;
    bottom_button(s, bx, POWER_Y, "Restart", inside(mx, my, bx, POWER_Y, 120, 32), rgb(240, 180, 60));
    bottom_button(s, bx + 160, POWER_Y, "Shut Down", inside(mx, my, bx + 160, POWER_Y, 130, 32), rgb(230, 80, 90));
}

void login_click(struct surface *s, int x, int y) {
    int cx = card_x(s), cy = card_y(s), fx = (s->w - FIELD_W) / 2;
    int bx = s->w / 2 - 150;
    if (inside(x, y, fx, BUTTON_Y, FIELD_W, 36))
        sign_in(0);
    else if (user_count > 1 && inside(x, y, cx + 20, cy + 186, 30, 30))
        login_key(0x102);
    else if (user_count > 1 && inside(x, y, cx + CARD_W - 48, cy + 186, 30, 30))
        login_key(0x103);
    else if (inside(x, y, bx, POWER_Y, 120, 32))
        power_reboot();
    else if (inside(x, y, bx + 160, POWER_Y, 130, 32))
        power_shutdown();
    wm_dirty();
}
