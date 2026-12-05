#include <gui/settings.h>
#include <drivers/sound.h>
#include <gui/window_manager.h>
#include <process/scheduler.h>
#include <fs/vfs.h>
#include <net/net.h>
#include <lib/printf.h>
#include <lib/string.h>

struct settings settings = { "x86_64-os", 0, 360, SCHED_RR, DEFAULT_QUANTUM_MS, MODE_DARK, 0, 0, 0, 1, "en_US", "us", 80, 0, 0 };

static const char *theme_names[THEMES] = { "blue", "green", "purple", "dark" };
static const char *policy_names[] = { "fcfs", "sjf", "priority", "rr", "mlfq" };
static const char *mode_names[MODES] = { "dark", "light", "contrast" };

static const uint32_t palette[THEMES][4] = {
    { 0x4682DC, 0x2355AA, 0x1E3A5F, 0x0C182A },
    { 0x3CA56E, 0x217A4B, 0x1C4A38, 0x0B1F17 },
    { 0x8C64D2, 0x5E3CA0, 0x3A2A5F, 0x150F28 },
    { 0x5A6478, 0x3A4252, 0x2A2E36, 0x0E1014 },
};

uint32_t theme_color(int which) {
    return palette[settings.theme][which];
}

const char *mode_name(int mode) {
    return mode >= 0 && mode < MODES ? mode_names[mode] : "?";
}

static int on_off(const char *v) {
    return strcmp(v, "on") == 0 || strcmp(v, "yes") == 0 || strcmp(v, "1") == 0;
}

const char *theme_name(int theme) {
    return theme >= 0 && theme < THEMES ? theme_names[theme] : "?";
}

static int parse_int(const char *s) {
    int sign = 1, v = 0;
    if (*s == '+' || *s == '-')
        sign = *s++ == '-' ? -1 : 1;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (*s++ - '0');
    return v * sign;
}

static void apply_line(char *line) {
    char *eq = line;
    while (*eq && *eq != '=')
        eq++;
    if (!*eq)
        return;
    *eq = 0;
    const char *key = line, *val = eq + 1;
    if (strcmp(key, "hostname") == 0) {
        strncpy(settings.hostname, val, sizeof settings.hostname - 1);
    } else if (strcmp(key, "timezone") == 0 && strncmp(val, "UTC", 3) == 0) {
        settings.tz_minutes = parse_int(val + 3) * 60;
    } else if (strcmp(key, "theme") == 0) {
        for (int i = 0; i < THEMES; i++)
            if (strcmp(val, theme_names[i]) == 0)
                settings.theme = i;
    } else if (strcmp(key, "scheduler") == 0) {
        for (int i = 0; i < 5; i++)
            if (strcmp(val, policy_names[i]) == 0)
                settings.policy = i;
    } else if (strcmp(key, "mode") == 0) {
        for (int i = 0; i < MODES; i++)
            if (strcmp(val, mode_names[i]) == 0)
                settings.mode = i;
    } else if (strcmp(key, "pointer") == 0) {
        settings.large_pointer = strcmp(val, "large") == 0;
    } else if (strcmp(key, "notifications") == 0) {
        settings.quiet = strcmp(val, "quiet") == 0;
    } else if (strcmp(key, "firewall") == 0) {
        settings.firewall = on_off(val);
    } else if (strcmp(key, "volume") == 0) {
        int v = parse_int(val);
        settings.volume = v < 0 ? 0 : v > 100 ? 100 : v;
    } else if (strcmp(key, "auto_signin") == 0) {
        settings.autologin = on_off(val);
    } else if (strcmp(key, "sound") == 0) {
        settings.mute = !on_off(val);
    } else if (strcmp(key, "autoupdate") == 0) {
        settings.autoupdate = on_off(val);
    } else if (strcmp(key, "language") == 0) {
        strncpy(settings.language, val, sizeof settings.language - 1);
    } else if (strcmp(key, "keyboard") == 0) {
        strncpy(settings.keyboard, val, sizeof settings.keyboard - 1);
    } else if (strcmp(key, "quantum_ms") == 0) {
        int q = parse_int(val);
        if (q >= 1 && q <= 1000)
            settings.quantum_ms = q;
    }
}

void settings_load(void) {
    struct file *f = vfs_open("/etc/config", O_READ);
    if (!f)
        return;
    char buf[1024];
    int64_t n = vfs_read(f, buf, sizeof buf - 1);
    vfs_close(f);
    if (n <= 0)
        return;
    buf[n] = 0;
    char *line = buf;
    for (char *p = buf; ; p++) {
        if (*p == '\n' || *p == 0) {
            int end = *p == 0;
            *p = 0;
            apply_line(line);
            if (end)
                break;
            line = p + 1;
        }
    }
}

void settings_apply(void) {
    sched_set_policy(settings.policy, settings.quantum_ms);
    net_block_incoming = settings.firewall;
    sound_set_volume(settings.volume, settings.mute);
    wm_dirty();
}

int settings_save(void) {
    static const char *const own[] = { "hostname", "timezone", "scheduler", "quantum_ms", "theme", "mode", "pointer",
                                       "notifications", "firewall", "autoupdate", "language", "keyboard", "volume",
                                       "sound", "auto_signin" };
    char old[1024], buf[1280];
    int n = 0, len = 0;
    struct file *f = vfs_open("/etc/config", O_READ);
    if (f) {
        int64_t r = vfs_read(f, old, sizeof old - 1);
        vfs_close(f);
        len = r > 0 ? (int)r : 0;
    }
    old[len] = 0;
    int h = settings.tz_minutes / 60;
    n = ksnprintf(buf, sizeof buf,
                  "hostname=%s\ntimezone=UTC%s%d\nscheduler=%s\nquantum_ms=%d\ntheme=%s\nmode=%s\npointer=%s\n"
                  "notifications=%s\nfirewall=%s\nautoupdate=%s\nlanguage=%s\nkeyboard=%s\nvolume=%d\nsound=%s\nauto_signin=%s\n",
                  settings.hostname, h >= 0 ? "+" : "-", h >= 0 ? h : -h, policy_names[settings.policy],
                  settings.quantum_ms, theme_names[settings.theme], mode_names[settings.mode],
                  settings.large_pointer ? "large" : "normal", settings.quiet ? "quiet" : "show",
                  settings.firewall ? "on" : "off", settings.autoupdate ? "on" : "off", settings.language,
                  settings.keyboard, settings.volume, settings.mute ? "off" : "on",
                  settings.autologin ? "on" : "off");
    char *line = old;
    while (*line) {
        char *end = line;
        while (*end && *end != '\n')
            end++;
        int last = *end == 0;
        *end = 0;
        int mine = 0;
        for (unsigned i = 0; i < sizeof own / sizeof *own; i++) {
            uint64_t k = strlen(own[i]);
            if (strncmp(line, own[i], k) == 0 && line[k] == '=')
                mine = 1;
        }
        if (!mine && *line && n + (int)strlen(line) + 2 < (int)sizeof buf)
            n += ksnprintf(buf + n, sizeof buf - n, "%s\n", line);
        if (last)
            break;
        line = end + 1;
    }
    f = vfs_open("/etc/config", O_CREATE | O_TRUNC);
    if (!f)
        return -1;
    int64_t w = vfs_write(f, buf, n);
    vfs_close(f);
    struct dirent st;
    if (w == n && vfs_stat("/disk/x86_64-os/etc", &st) == 0 && st.type == DT_DIR) {
        f = vfs_open("/disk/x86_64-os/etc/config", O_CREATE | O_TRUNC | O_WRITE);
        if (!f)
            return -1;
        w = vfs_write(f, buf, n);
        vfs_close(f);
    }
    return w == n ? 0 : -1;
}
