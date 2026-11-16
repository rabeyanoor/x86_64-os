#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/settings.h>
#include <gui/notification.h>
#include <fs/vfs.h>
#include <fs/gpt.h>
#include <fs/fat32.h>
#include <kernel/boot_info.h>
#include <drivers/virtio_blk.h>
#include <drivers/serial.h>
#include <net/net.h>
#include <process/scheduler.h>
#include <arch/power.h>
#include <mm/heap.h>
#include <lib/printf.h>
#include <lib/string.h>
#include "sha256.h"

#define SIDE_W 170
#define FIELDS 4

enum { P_WELCOME, P_LANGUAGE, P_KEYBOARD, P_NETWORK, P_DISK, P_USER, P_SUMMARY, P_INSTALL, P_DONE, PAGES };
enum { F_FULL, F_USER, F_PASS, F_CONFIRM };

static const char *const steps_left[PAGES] = {
    "Welcome", "Language", "Keyboard", "Network", "Disk", "User", "Summary", "Install", "Finish",
};
static const char *const work_steps[] = {
    "Creating the partition table", "Formatting the EFI partition", "Copying the boot loader",
    "Copying the system", "Creating the user", "Verifying the files",
};
#define WORK_STEPS (int)(sizeof work_steps / sizeof *work_steps)
static const char *const field_names[FIELDS] = { "Full name", "Username", "Password", "Confirm password" };

static int page;
static char fields[FIELDS][32];
static int focus_field;
static char error[96];
static int agreed;
static volatile int step, percent, running, failed;
static char key_test[40];
static char fail_reason[96];

struct copy {
    const char *module;
    const char *target;
    uint32_t crc;
    uint64_t size;
};

static struct copy copies[] = {
    { "BOOTX64.EFI", "/disk/EFI/BOOT/BOOTX64.EFI", 0, 0 },
    { "kernel.elf", "/disk/boot/kernel.elf", 0, 0 },
    { "initrd.tar", "/disk/boot/initrd.tar", 0, 0 },
    { "wallpaper.png", "/disk/boot/wallpaper.png", 0, 0 },
};
#define COPIES (int)(sizeof copies / sizeof *copies)

static void log_line(const char *text) {
    serial_write("installer: ");
    serial_write(text);
    serial_write("\n");
}

static void disk_label(char *out, int size) {
    uint64_t mb = blk_sectors() / 2048;
    if (mb >= 10240)
        ksnprintf(out, size, "%s, %lu GB", blk_model(), mb / 1024);
    else
        ksnprintf(out, size, "%s, %lu MB", blk_model(), mb);
}

static int valid_user(const char *u) {
    if (!(u[0] >= 'a' && u[0] <= 'z') || strcmp(u, "root") == 0)
        return 0;
    for (const char *p = u; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '-'))
            return 0;
    return 1;
}

static int check_user_page(void) {
    if (!fields[F_FULL][0])
        strcpy(error, "Enter your full name.");
    else if (!valid_user(fields[F_USER]))
        strcpy(error, "Username: start with a-z, then a-z, 0-9, _ or -.");
    else if (strlen(fields[F_PASS]) < 4)
        strcpy(error, "The password needs at least 4 characters.");
    else if (strcmp(fields[F_PASS], fields[F_CONFIRM]) != 0)
        strcpy(error, "The passwords do not match.");
    else
        error[0] = 0;
    return error[0] == 0;
}

static int write_text(const char *path, const char *text) {
    struct file *f = vfs_open(path, O_CREATE | O_TRUNC | O_WRITE);
    if (!f)
        return -1;
    int64_t n = (int64_t)strlen(text);
    int r = vfs_write(f, text, n) == n ? 0 : -1;
    vfs_close(f);
    return r;
}

static int write_blob(const char *path, const void *data, uint64_t size) {
    struct file *f = vfs_open(path, O_CREATE | O_TRUNC | O_WRITE);
    if (!f)
        return -1;
    int r = vfs_write(f, data, size) == (int64_t)size ? 0 : -1;
    vfs_close(f);
    return r;
}

static int verify(const char *path, uint64_t size, uint32_t crc) {
    uint8_t *buf = kmalloc(size + 1);
    struct file *f = buf ? vfs_open(path, O_READ) : 0;
    if (!f) {
        kfree(buf);
        return -1;
    }
    uint64_t got = 0;
    int64_t n;
    while (got < size + 1 && (n = vfs_read(f, buf + got, size + 1 - got)) > 0)
        got += (uint64_t)n;
    vfs_close(f);
    int ok = got == size && crc32(buf, size) == crc;
    kfree(buf);
    return ok ? 0 : -1;
}

static const char *const home_dirs[] = { "Desktop", "Documents", "Downloads", "Music", "Pictures", "Videos" };

static int fail(const char *why) {
    strncpy(fail_reason, why, sizeof fail_reason - 1);
    char line[128];
    ksnprintf(line, sizeof line, "failed: %s", why);
    log_line(line);
    failed = 1;
    return -1;
}

static int make_dirs(const char *user) {
    static const char *const dirs[] = {
        "/disk/EFI", "/disk/EFI/BOOT", "/disk/boot", "/disk/boot/limine", "/disk/x86_64-os",
        "/disk/x86_64-os/etc", "/disk/home",
    };
    for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++)
        if (vfs_mkdir(dirs[i], UID_ROOT))
            return -1;
    char path[PATH_MAX];
    ksnprintf(path, sizeof path, "/disk/home/%s", user);
    if (vfs_mkdir(path, UID_ROOT))
        return -1;
    for (unsigned i = 0; i < sizeof home_dirs / sizeof *home_dirs; i++) {
        ksnprintf(path, sizeof path, "/disk/home/%s/%s", user, home_dirs[i]);
        if (vfs_mkdir(path, UID_ROOT))
            return -1;
    }
    return 0;
}

static const char limine_conf[] =
    "timeout: 3\nserial: yes\ninterface_branding: x86_64-os\ninterface_branding_colour: 7\n"
    "interface_help_hidden: yes\nwallpaper: boot():/boot/wallpaper.png\nwallpaper_style: stretched\n"
    "term_background: 60080c20\nterm_foreground: e6ebff\nterm_margin: 120\nterm_margin_gradient: 40\n\n"
    "/x86_64-os\n    protocol: limine\n    path: boot():/boot/kernel.elf\n"
    "    module_path: boot():/boot/initrd.tar\n    cmdline: installed=on\n\n"
    "/Safe Mode (no network)\n    protocol: limine\n    path: boot():/boot/kernel.elf\n"
    "    module_path: boot():/boot/initrd.tar\n    cmdline: installed=on net=off\n\n"
    "/Recovery Tools\n    protocol: limine\n    path: boot():/boot/kernel.elf\n"
    "    module_path: boot():/boot/initrd.tar\n    cmdline: installed=on recovery=on\n";

static int write_accounts(void) {
    const char *user = fields[F_USER];
    uint32_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    uint64_t seed[2] = { (uint64_t)hi << 32 | lo, (uint64_t)(uintptr_t)&seed };
    uint8_t r[32];
    sha256(seed, sizeof seed, r);
    char salt[17], digest[65];
    sha256_hex(r, 8, salt);
    sha256_derive(salt, fields[F_PASS], digest);
    char *buf = kmalloc(1024);
    if (!buf)
        return -1;
    int res = 0;
    ksnprintf(buf, 1024, "root:x:0:0:Administrator:/root:/bin/shell\n%s:x:1000:1000:%s:/disk/home/%s:/bin/shell\n",
              user, fields[F_FULL], user);
    res |= write_text("/disk/x86_64-os/etc/passwd", buf);
    ksnprintf(buf, 1024, "root:x:0:\nadmin:x:10:%s\nusers:x:100:%s\n", user, user);
    res |= write_text("/disk/x86_64-os/etc/group", buf);
    ksnprintf(buf, 1024, "root:!\n%s:$5$%s$%s\n", user, salt, digest);
    res |= write_text("/disk/x86_64-os/etc/shadow", buf);
    int h = settings.tz_minutes / 60;
    ksnprintf(buf, 1024,
              "hostname=%s\ntimezone=UTC%s%d\nscheduler=rr\nquantum_ms=10\ntheme=%s\nmode=%s\nlanguage=%s\n"
              "keyboard=%s\nautoupdate=on\n",
              settings.hostname, h >= 0 ? "+" : "-", h >= 0 ? h : -h, theme_name(settings.theme),
              mode_name(settings.mode), settings.language, settings.keyboard);
    res |= write_text("/disk/x86_64-os/etc/config", buf);
    kfree(buf);
    return res;
}

static void install_thread(void *arg) {
    (void)arg;
    char line[128];
    for (int i = 0; i < COPIES; i++) {
        copies[i].size = 0;
        const void *data = boot_module(copies[i].module, &copies[i].size);
        if (!data && i < 3) {
            fail("this boot entry did not load the system files; start the live system from the ISO");
            running = 0;
            return;
        }
        copies[i].crc = data ? crc32(data, copies[i].size) : 0;
    }
    step = 0;
    percent = 2;
    log_line("start");
    struct dirent st;
    if (vfs_stat("/disk", &st) == 0 && fat_mounted() && vfs_umount("/disk")) {
        fail("the disk is in use; close files on /disk and try again");
        running = 0;
        return;
    }
    uint64_t start, count;
    if (gpt_write_single(blk_sectors(), "x86_64-os", &start, &count)) {
        fail("could not write the partition table");
        running = 0;
        return;
    }
    ksnprintf(line, sizeof line, "partition 1 at sector %lu, %lu MB", start, count / 2048);
    log_line(line);
    step = 1;
    percent = 10;
    if (fat_format(start, count, "X86_64OS") || vfs_mount("/dev/vda", "/disk", "fat32")) {
        fail("could not format the EFI partition");
        running = 0;
        return;
    }
    log_line("formatted FAT32");
    if (make_dirs(fields[F_USER])) {
        fail("could not create folders");
        running = 0;
        return;
    }
    step = 2;
    percent = 20;
    for (int i = 0; i < COPIES; i++) {
        if (i == 1)
            step = 3;
        uint64_t size;
        const void *data = boot_module(copies[i].module, &size);
        if (!data)
            continue;
        if (write_blob(copies[i].target, data, size)) {
            fail("could not copy the system files");
            running = 0;
            return;
        }
        percent = 20 + (i + 1) * 15;
        ksnprintf(line, sizeof line, "copied %s (%lu KB)", copies[i].target, size / 1024);
        log_line(line);
    }
    if (write_text("/disk/boot/limine/limine.conf", limine_conf)) {
        fail("could not write the boot menu");
        running = 0;
        return;
    }
    step = 4;
    percent = 85;
    if (write_accounts()) {
        fail("could not create the user");
        running = 0;
        return;
    }
    ksnprintf(line, sizeof line, "user %s created", fields[F_USER]);
    log_line(line);
    step = 5;
    percent = 90;
    int checked = 0;
    for (int i = 0; i < COPIES; i++) {
        if (!copies[i].size)
            continue;
        if (verify(copies[i].target, copies[i].size, copies[i].crc)) {
            ksnprintf(line, sizeof line, "%s does not match the original", copies[i].target);
            fail(line);
            running = 0;
            return;
        }
        checked++;
    }
    ksnprintf(line, sizeof line, "verified %d files", checked);
    log_line(line);
    step = WORK_STEPS;
    percent = 100;
    log_line("done");
    notify("x86_64-os was installed");
    page = P_DONE;
    running = 0;
    wm_dirty();
}

int installer_repair_boot(char *msg, int size) {
    struct dirent st;
    if (!fat_mounted() || vfs_stat("/disk/EFI/BOOT", &st) || st.type != DT_DIR) {
        ksnprintf(msg, size, "no installed system on /disk");
        return -1;
    }
    vfs_mkdir("/disk/boot", UID_ROOT);
    vfs_mkdir("/disk/boot/limine", UID_ROOT);
    if (write_text("/disk/boot/limine/limine.conf", limine_conf)) {
        ksnprintf(msg, size, "could not write the boot menu");
        return -1;
    }
    int restored = 0;
    for (int i = 0; i < COPIES; i++) {
        uint64_t size_b;
        const void *data = boot_module(copies[i].module, &size_b);
        if (!data)
            continue;
        if (write_blob(copies[i].target, data, size_b) || verify(copies[i].target, size_b, crc32(data, size_b))) {
            ksnprintf(msg, size, "could not restore %s", copies[i].target);
            return -1;
        }
        restored++;
    }
    int ok = vfs_stat("/disk/EFI/BOOT/BOOTX64.EFI", &st) == 0 && vfs_stat("/disk/boot/kernel.elf", &st) == 0;
    ksnprintf(msg, size, ok ? "boot menu rewritten, %d files restored and verified"
                            : "boot menu rewritten; start from the USB stick to restore missing files (%d)", restored);
    log_line(msg);
    return ok ? 0 : -1;
}

static void steps_sidebar(struct surface *s, int x, int y, int h) {
    ui_sidebar(s, x, y, SIDE_W, h);
    gfx_star(s, x + 30, y + 26, 14, 0xFFF0A0, 0xF09628);
    gfx_text(s, x + 52, y + 18, "Installer", UI_TEXT);
    for (int i = 0; i < PAGES; i++) {
        uint32_t dot = i < page ? UI_GOOD : i == page ? ui_accent() : UI_MUTED;
        ui_side_item(s, x, y + 60 + i * 32, SIDE_W, steps_left[i], dot, i == page);
    }
}

static void radio(struct surface *s, int x, int y, const char *label, int on, int enabled) {
    ui_radio(s, x, y, label, on, enabled);
}

static void ip_text(uint32_t ip, char *out, int size) {
    ksnprintf(out, size, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

static void text_field(struct surface *s, int x, int y, int w, int i) {
    gfx_text(s, x, y, field_names[i], UI_DIM);
    gfx_round(s, x, y + 20, w, 30, 8, UI_SIDE, 255);
    gfx_round_frame(s, x, y + 20, w, 30, 8, i == focus_field ? ui_accent() : UI_LINE, 255);
    int len = (int)strlen(fields[i]);
    if (i >= F_PASS) {
        for (int k = 0; k < len && k < 30; k++)
            gfx_circle(s, x + 14 + k * 10, y + 35, 3, UI_TEXT);
    } else {
        gfx_text(s, x + 10, y + 27, fields[i], UI_TEXT);
    }
    if (i == focus_field) {
        int cx = i >= F_PASS ? x + 10 + len * 10 : x + 10 + gfx_text_width(fields[i]);
        gfx_fill(s, cx, y + 26, 2, 18, ui_accent());
    }
}

static void nav(struct surface *s, int x, int y, int w, int h, const char *next, int next_on) {
    ui_button(s, x + w - 230, y + h - 50, 100, 32, "Back", 0);
    gfx_round(s, x + w - 120, y + h - 50, 100, 32, 8, next_on ? ui_accent() : UI_TRACK, 255);
    gfx_text(s, x + w - 70 - gfx_text_width(next) / 2, y + h - 42, next, next_on ? 0xFFFFFF : UI_DIM);
}

static void installer_draw(struct window *w, struct surface *s, int x, int y) {
    ui_background(s, x, y, w->w, w->h);
    steps_sidebar(s, x, y, w->h);
    int px = x + SIDE_W + 28, pw = w->w - SIDE_W - 56, py = y + 24;
    char line[96];
    if (page == P_WELCOME) {
        gfx_star(s, px + pw / 2, py + 60, 40, 0xFFF0A0, 0xF09628);
        const char *t = "Welcome to the x86_64-os Installer";
        ui_title(s, px + (pw - gfx_text_width(t)) / 2, py + 120, t);
        t = "A simple and safe way to put x86_64-os on this computer.";
        gfx_text(s, px + (pw - gfx_text_width(t)) / 2, py + 146, t, UI_DIM);
        ui_button(s, px + pw / 2 - 200, py + 200, 180, 36, "Try x86_64-os", 0);
        ui_button(s, px + pw / 2 + 20, py + 200, 180, 36, "Install x86_64-os", 1);
        t = "Read the installation guide in the Help app.";
        gfx_text(s, px + (pw - gfx_text_width(t)) / 2, py + 260, t, UI_DIM);
    } else if (page == P_LANGUAGE) {
        ui_title(s, px, py, "Choose your language");
        radio(s, px, py + 40, "English (United States)", 1, 1);
        radio(s, px, py + 68, "Bengali (planned for a later release)", 0, 0);
        gfx_text(s, px, py + 112, "The language can be changed later in Settings.", UI_DIM);
        nav(s, x, y, w->w, w->h, "Next", 1);
    } else if (page == P_KEYBOARD) {
        ui_title(s, px, py, "Keyboard layout");
        radio(s, px, py + 40, "English (US)", 1, 1);
        radio(s, px, py + 68, "Bengali (Bijoy), planned", 0, 0);
        gfx_text(s, px, py + 112, "Type here to test your keyboard:", UI_DIM);
        ui_field(s, px, py + 134, pw, key_test, "Type something...", 1);
        nav(s, x, y, w->w, w->h, "Next", 1);
    } else if (page == P_NETWORK) {
        ui_title(s, px, py, "Network");
        ui_card(s, px, py + 34, pw, 74);
        gfx_circle(s, px + 24, py + 58, 9, net_cfg.up ? UI_GOOD : UI_MUTED);
        gfx_text(s, px + 44, py + 48, "Wired (Ethernet)", UI_TEXT);
        if (net_cfg.up) {
            ip_text(net_cfg.ip, line, sizeof line);
            char status[64];
            ksnprintf(status, sizeof status, "Connected, address %s", line);
            gfx_text(s, px + 44, py + 70, status, UI_GOOD);
        } else {
            gfx_text(s, px + 44, py + 70, "Not connected", UI_DIM);
        }
        ui_card(s, px, py + 120, pw, 56);
        gfx_circle(s, px + 24, py + 148, 9, UI_MUTED);
        gfx_text(s, px + 44, py + 132, "Wi-Fi", UI_TEXT);
        gfx_text(s, px + 44, py + 152, "No Wi-Fi adapter was found.", UI_DIM);
        gfx_text(s, px, py + 196, "A connection is optional: x86_64-os installs offline.", UI_DIM);
        nav(s, x, y, w->w, w->h, "Next", 1);
    } else if (page == P_DISK) {
        ui_title(s, px, py, "Select the installation disk");
        if (!blk_present()) {
            gfx_text(s, px, py + 40, "No disk was found. Attach a disk and restart.", UI_BAD);
        } else {
            ui_card(s, px, py + 34, pw, 64);
            gfx_round(s, px + 14, py + 46, 40, 40, 8, 0x3A4C8E, 255);
            gfx_fill(s, px + 22, py + 60, 24, 12, 0xC8D0E6);
            disk_label(line, sizeof line);
            ui_title(s, px + 70, py + 48, line);
            uint64_t s0, c0;
            ksnprintf(line, sizeof line, "%s, %s", blk_bus(),
                      gpt_first_partition(&s0, &c0) == 0 ? "has a GPT partition table" : "no partition table");
            gfx_text(s, px + 70, py + 70, line, UI_DIM);
            ui_check(s, px + pw - 30, py + 66, 10, ui_accent());
            gfx_text(s, px, py + 124, "Installation type", UI_TEXT);
            radio(s, px, py + 150, "Erase the disk and install x86_64-os", 1, 1);
            radio(s, px, py + 178, "Install alongside another system (not available yet)", 0, 0);
            radio(s, px, py + 206, "Manual partitioning (not available yet)", 0, 0);
            gfx_text(s, px, py + 244, "Everything on this disk will be deleted.", UI_WARN);
        }
        nav(s, x, y, w->w, w->h, "Next", blk_present());
    } else if (page == P_USER) {
        ui_title(s, px, py, "Create your account");
        for (int i = 0; i < FIELDS; i++)
            text_field(s, px, py + 30 + i * 60, pw, i);
        if (error[0])
            gfx_text(s, px, py + 274, error, UI_BAD);
        nav(s, x, y, w->w, w->h, "Next", 1);
    } else if (page == P_SUMMARY) {
        ui_title(s, px, py, "Ready to install");
        ui_card(s, px, py + 30, pw, 134);
        disk_label(line, sizeof line);
        gfx_text(s, px + 16, py + 44, "Disk", UI_DIM);
        gfx_text(s, px + 130, py + 44, line, UI_TEXT);
        gfx_text(s, px + 16, py + 68, "Partitions", UI_DIM);
        gfx_text(s, px + 130, py + 68, "GPT: 1 EFI System partition, FAT32", UI_TEXT);
        gfx_text(s, px + 16, py + 92, "Account", UI_DIM);
        ksnprintf(line, sizeof line, "%s (%s), administrator", fields[F_FULL], fields[F_USER]);
        ui_text_fit(s, px + 130, py + 92, pw - 140, line, UI_TEXT);
        gfx_text(s, px + 16, py + 116, "Boot", UI_DIM);
        gfx_text(s, px + 130, py + 116, "UEFI with Limine", UI_TEXT);
        gfx_text(s, px + 16, py + 140, "Files", UI_DIM);
        gfx_text(s, px + 130, py + 140, "homes and settings are kept on the disk", UI_TEXT);
        gfx_round(s, px, py + 186, 18, 18, 4, agreed ? ui_accent() : UI_SIDE, 255);
        gfx_round_frame(s, px, py + 186, 18, 18, 4, UI_LINE, 255);
        if (agreed)
            ui_check(s, px + 9, py + 195, 6, ui_accent());
        gfx_text(s, px + 28, py + 187, "I understand that all data on this disk will be erased.", UI_WARN);
        nav(s, x, y, w->w, w->h, "Install", agreed);
    } else if (page == P_INSTALL) {
        ui_ring(s, px + 70, py + 100, 56, percent, ui_accent());
        ksnprintf(line, sizeof line, "%d%%", percent);
        ui_title(s, px + 70 - gfx_text_width(line) / 2, py + 92, line);
        ui_title(s, px + 160, py + 40, failed ? "Installation failed" : "Installing x86_64-os...");
        for (int i = 0; i < WORK_STEPS; i++) {
            int ry = py + 72 + i * 26;
            if (i < step)
                ui_check(s, px + 168, ry + 8, 7, UI_GOOD);
            else
                gfx_circle(s, px + 168, ry + 8, 7, i == step && !failed ? ui_accent() : 0x3A4466);
            gfx_text(s, px + 186, ry, work_steps[i], i <= step ? UI_TEXT : UI_DIM);
        }
        if (failed) {
            ui_text_fit(s, px, py + 250, pw, fail_reason, UI_BAD);
            ui_button(s, px, py + 280, 120, 32, "Back", 0);
        }
    } else {
        ui_check(s, px + pw / 2, py + 70, 40, UI_GOOD);
        const char *t = "Installation complete";
        ui_title(s, px + (pw - gfx_text_width(t)) / 2, py + 130, t);
        t = "Remove the installation media, then restart.";
        gfx_text(s, px + (pw - gfx_text_width(t)) / 2, py + 156, t, UI_DIM);
        t = "The installed system starts with UEFI.";
        gfx_text(s, px + (pw - gfx_text_width(t)) / 2, py + 176, t, UI_DIM);
        ui_button(s, px + pw / 2 - 200, py + 220, 180, 36, "Keep using live", 0);
        ui_button(s, px + pw / 2 + 20, py + 220, 180, 36, "Restart now", 1);
    }
}

static void go(int p) {
    page = p;
    error[0] = 0;
    char line[48];
    ksnprintf(line, sizeof line, "page %s", steps_left[p]);
    log_line(line);
}

static void next(void) {
    if (page >= P_LANGUAGE && page <= P_NETWORK)
        go(page + 1);
    else if (page == P_DISK && blk_present())
        go(P_USER);
    else if (page == P_USER && check_user_page())
        go(P_SUMMARY);
    else if (page == P_SUMMARY && agreed && !running) {
        go(P_INSTALL);
        running = 1;
        failed = 0;
        step = 0;
        percent = 0;
        thread_create("installer", install_thread, 0);
    }
}

static void installer_click(struct window *w, int x, int y) {
    int px = SIDE_W + 28, pw = w->w - SIDE_W - 56, py = 24;
    if (page == P_WELCOME) {
        if (ui_hit(x, y, px + pw / 2 - 200, py + 200, 180, 36))
            wm_hide(w);
        if (ui_hit(x, y, px + pw / 2 + 20, py + 200, 180, 36))
            go(P_LANGUAGE);
    } else if (page == P_DONE) {
        if (ui_hit(x, y, px + pw / 2 - 200, py + 220, 180, 36))
            wm_hide(w);
        if (ui_hit(x, y, px + pw / 2 + 20, py + 220, 180, 36))
            power_reboot();
    } else if (page == P_INSTALL) {
        if (failed && ui_hit(x, y, px, py + 280, 120, 32))
            go(P_SUMMARY);
    } else {
        if (page == P_USER)
            for (int i = 0; i < FIELDS; i++)
                if (ui_hit(x, y, px, py + 50 + i * 60, pw, 30))
                    focus_field = i;
        if (page == P_SUMMARY && ui_hit(x, y, px, py + 182, pw, 26))
            agreed = !agreed;
        if (ui_hit(x, y, w->w - 230, w->h - 50, 100, 32))
            go(page - 1);
        if (ui_hit(x, y, w->w - 120, w->h - 50, 100, 32))
            next();
    }
}

static void installer_key(struct window *w, int key) {
    (void)w;
    if (page == P_KEYBOARD && key != '\n') {
        int len = (int)strlen(key_test);
        if (key == '\b' && len)
            key_test[len - 1] = 0;
        else if (key >= 32 && key < 127 && len < (int)sizeof key_test - 1) {
            key_test[len] = (char)key;
            key_test[len + 1] = 0;
        }
        wm_dirty();
        return;
    }
    if (page != P_USER) {
        if (key == '\n')
            next();
        return;
    }
    char *f = fields[focus_field];
    int len = (int)strlen(f);
    if (key == '\t') {
        focus_field = (focus_field + 1) % FIELDS;
    } else if (key == '\n') {
        if (focus_field < FIELDS - 1)
            focus_field++;
        else
            next();
    } else if (key == '\b') {
        if (len)
            f[len - 1] = 0;
    } else if (key >= 32 && key < 127 && len < (int)sizeof fields[0] - 1) {
        f[len] = (char)key;
        f[len + 1] = 0;
    }
    wm_dirty();
}

struct window *installer_create(int x, int y) {
    struct window *w = wm_create("Install x86_64-os", x, y, 720, 440);
    w->draw = installer_draw;
    w->click = installer_click;
    w->key = installer_key;
    w->resizable = 0;
    return w;
}
