#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/ui.h>
#include <gui/notification.h>
#include <fs/gpt.h>
#include <fs/fat32.h>
#include <fs/vfs.h>
#include <drivers/virtio_blk.h>
#include <drivers/timer.h>
#include <drivers/serial.h>
#include <mm/heap.h>
#include <process/scheduler.h>
#include <lib/printf.h>
#include <lib/string.h>

#define CARD_H   86
#define MAX_PARTS 4
#define BENCH_MB 4

enum { D_SYSTEM, D_DISK, DEVICES };

struct disk_state {
    int selected;
    int healthy;
    int checked;
    uint64_t read_kbps;
    int parts;
    struct gpt_part part[MAX_PARTS];
    char message[80];
    volatile int running;
};

static struct disk_state st;

static void size_text(char *out, int size, uint64_t kb) {
    if (kb >= 10 * 1024 * 1024)
        ksnprintf(out, size, "%lu GB", kb / (1024 * 1024));
    else if (kb >= 10 * 1024)
        ksnprintf(out, size, "%lu MB", kb / 1024);
    else
        ksnprintf(out, size, "%lu KB", kb);
}

static void scan(void) {
    st.parts = 0;
    for (int i = 0; i < 128 && st.parts < MAX_PARTS; i++)
        if (gpt_partition(i, &st.part[st.parts]) == 0)
            st.parts++;
    uint8_t sec[SECTOR_SIZE];
    st.healthy = blk_present() && blk_read(0, 1, sec) == 0 && blk_read(blk_sectors() - 1, 1, sec) == 0;
    st.checked = 1;
}

static void benchmark(void *arg) {
    (void)arg;
    uint32_t chunk = 128;
    uint8_t *buf = kmalloc(chunk * SECTOR_SIZE);
    if (!buf) {
        strcpy(st.message, "Not enough memory for the test.");
        st.running = 0;
        return;
    }
    uint64_t total = (uint64_t)BENCH_MB * 2048, done = 0;
    if (total > blk_sectors())
        total = blk_sectors() / chunk * chunk;
    uint64_t start = uptime_ms();
    int err = 0;
    while (done < total && !err) {
        err = blk_read(done, chunk, buf) != 0;
        done += chunk;
    }
    uint64_t ms = uptime_ms() - start;
    kfree(buf);
    if (err) {
        st.healthy = 0;
        strcpy(st.message, "A read failed. The disk may be damaged.");
    } else {
        st.read_kbps = done / 2 * 1000 / (ms ? ms : 1);
        ksnprintf(st.message, sizeof st.message, "Read %lu MB in %lu ms: %lu MB/s", done / 2048, ms, st.read_kbps / 1024);
    }
    char line[96];
    ksnprintf(line, sizeof line, "disks: benchmark %s\n", st.message);
    serial_write(line);
    st.running = 0;
    wm_dirty();
}

static void bar(struct surface *s, int x, int y, int w, uint64_t used, uint64_t total) {
    gfx_round(s, x, y, w, 10, 5, UI_TRACK, 255);
    int fw = total ? (int)(used * (uint64_t)w / total) : 0;
    if (fw > 8)
        gfx_round(s, x, y, fw, 10, 5, ui_accent(), 255);
}

static void device_card(struct surface *s, int x, int y, int w, int index, int selected) {
    gfx_round(s, x, y, w, CARD_H, 10, selected ? gfx_mix(UI_CARD, ui_accent(), 50) : UI_CARD, 255);
    gfx_round_frame(s, x, y, w, CARD_H, 10, selected ? ui_accent() : UI_LINE, 255);
    char line[96], a[24], b[24];
    if (index == D_SYSTEM) {
        ui_disk(s, x + 14, y + 14, 0x8C64D2);
        ui_title(s, x + 68, y + 14, "System (memory)");
        uint64_t used = vfs_used_bytes() / 1024;
        size_text(a, sizeof a, used);
        ksnprintf(line, sizeof line, "ramfs at /, %s used", a);
        gfx_text(s, x + 68, y + 36, line, UI_DIM);
        gfx_text(s, x + w - 90, y + 14, "Live", UI_GOOD);
        return;
    }
    ui_disk(s, x + 14, y + 14, 0x3C7DDC);
    if (!blk_present()) {
        ui_title(s, x + 68, y + 14, "No disk");
        gfx_text(s, x + 68, y + 36, "Attach a disk to install or keep files.", UI_DIM);
        return;
    }
    size_text(a, sizeof a, blk_sectors() / 2);
    ksnprintf(line, sizeof line, "%s  %s", blk_model(), a);
    ui_title(s, x + 68, y + 14, line);
    ksnprintf(line, sizeof line, "%s%s, %s", blk_bus(), blk_count() > 1 ? " (first of several)" : "",
              gpt_present() ? "GPT" : "no partition table");
    gfx_text(s, x + 68, y + 36, line, UI_DIM);
    gfx_text(s, x + w - 90, y + 14, st.healthy ? "Healthy" : "Errors", st.healthy ? UI_GOOD : UI_BAD);
    if (fat_mounted() && fat_total_kb()) {
        uint64_t used = fat_total_kb() - fat_free_kb();
        size_text(a, sizeof a, used);
        size_text(b, sizeof b, fat_total_kb());
        ksnprintf(line, sizeof line, "%s of %s used", a, b);
        bar(s, x + 68, y + 60, w - 260, used, fat_total_kb());
        gfx_text(s, x + w - 180, y + 56, line, UI_DIM);
    }
}

static void disks_draw(struct window *w, struct surface *s, int x, int y) {
    if (!st.checked)
        scan();
    ui_background(s, x, y, w->w, w->h);
    ui_title(s, x + 20, y + 16, "Disks");
    int cw = w->w - 40;
    for (int i = 0; i < DEVICES; i++)
        device_card(s, x + 20, y + 46 + i * (CARD_H + 10), cw, i, st.selected == i);
    int py = y + 46 + DEVICES * (CARD_H + 10) + 6;
    char line[96], a[24];
    if (st.selected == D_DISK && blk_present()) {
        ui_section(s, x + 20, py, cw, "Partitions");
        if (!st.parts)
            gfx_text(s, x + 20, py + 32, "No partitions.", UI_DIM);
        uint64_t total = blk_sectors();
        int lx = x + 20, lw = cw;
        gfx_round(s, lx, py + 32, lw, 22, 6, UI_TRACK, 255);
        for (int i = 0; i < st.parts; i++) {
            struct gpt_part *p = &st.part[i];
            int px = lx + (int)(p->start * (uint64_t)lw / total), pw = (int)(p->count * (uint64_t)lw / total);
            gfx_round(s, px, py + 32, pw > 6 ? pw : 6, 22, 6, p->efi ? 0x3C7DDC : 0xA06EE6, 255);
            size_text(a, sizeof a, p->count / 2);
            ksnprintf(line, sizeof line, "%d  %s  %s  %s", i + 1, p->name[0] ? p->name : "(no name)",
                      p->efi ? "EFI System, FAT32" : "data", a);
            gfx_text(s, x + 20, py + 64 + i * 20, line, UI_TEXT);
        }
    } else if (st.selected == D_SYSTEM) {
        ui_section(s, x + 20, py, cw, "Mounted file systems");
        struct mount_info m;
        for (int i = 0; vfs_mount_info(i, &m) == 1 && i < 6; i++) {
            ksnprintf(line, sizeof line, "%-10s %-6s %s", m.target, m.type, m.source);
            gfx_mono(s, x + 20, py + 32 + i * 20, line, UI_TEXT);
        }
    }
    if (st.message[0])
        ui_text_fit(s, x + 20, y + w->h - 70, cw, st.message, UI_DIM);
    ui_button(s, x + w->w - 270, y + w->h - 44, 120, 30, "Check", 0);
    ui_button(s, x + w->w - 140, y + w->h - 44, 120, 30, st.running ? "Testing..." : "Benchmark", 1);
}

static void disks_click(struct window *w, int x, int y) {
    for (int i = 0; i < DEVICES; i++)
        if (ui_hit(x, y, 20, 46 + i * (CARD_H + 10), w->w - 40, CARD_H))
            st.selected = i;
    if (ui_hit(x, y, w->w - 270, w->h - 44, 120, 30)) {
        scan();
        ksnprintf(st.message, sizeof st.message, blk_present() ? (st.healthy ? "The disk answers reads. %d partition%s."
                                                                             : "The disk did not answer a read.")
                                                               : "No disk attached.",
                  st.parts, st.parts == 1 ? "" : "s");
        char line[96];
        ksnprintf(line, sizeof line, "disks: check %s\n", st.message);
        serial_write(line);
    }
    if (ui_hit(x, y, w->w - 140, w->h - 44, 120, 30) && !st.running) {
        if (!blk_present()) {
            strcpy(st.message, "No disk to test.");
        } else {
            st.running = 1;
            strcpy(st.message, "Reading the first 4 MB...");
            thread_create("disk-bench", benchmark, 0);
        }
    }
}

struct window *disks_create(int x, int y) {
    st.selected = blk_present() ? D_DISK : D_SYSTEM;
    struct window *w = wm_create("Disks", x, y, 620, 420);
    w->draw = disks_draw;
    w->click = disks_click;
    w->resizable = 0;
    return w;
}
