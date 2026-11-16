#include <fs/gpt.h>
#include <drivers/virtio_blk.h>
#include <mm/heap.h>
#include <lib/string.h>

#define ENTRIES      128
#define ENTRY_SIZE   128
#define TABLE_SECTORS (ENTRIES * ENTRY_SIZE / SECTOR_SIZE)

static const uint8_t esp_type[16] = {
    0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B,
};

uint32_t crc32(const void *data, uint64_t len) {
    const uint8_t *p = data;
    uint32_t c = 0xFFFFFFFF;
    for (uint64_t i = 0; i < len; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = c & 1 ? (c >> 1) ^ 0xEDB88320 : c >> 1;
    }
    return ~c;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }
static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t get64(const uint8_t *p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }

static void random_guid(uint8_t out[16]) {
    uint32_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    uint64_t x = ((uint64_t)hi << 32 | lo) ^ 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < 16; i++) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        out[i] = (uint8_t)(x >> 32);
    }
    out[7] = (out[7] & 0x0F) | 0x40;
    out[8] = (out[8] & 0x3F) | 0x80;
}

int gpt_first_partition(uint64_t *start, uint64_t *count) {
    uint8_t sec[SECTOR_SIZE];
    if (!blk_present() || blk_read(1, 1, sec) || memcmp(sec, "EFI PART", 8) != 0)
        return -1;
    uint64_t table = get64(sec + 72);
    if (blk_read(table, 1, sec))
        return -1;
    static const uint8_t none[16];
    if (memcmp(sec, none, 16) == 0)
        return -1;
    uint64_t first = get64(sec + 32), last = get64(sec + 40);
    if (last < first)
        return -1;
    *start = first;
    *count = last - first + 1;
    return 0;
}

int gpt_partition(int index, struct gpt_part *out) {
    uint8_t sec[SECTOR_SIZE];
    if (index < 0 || !blk_present() || blk_read(1, 1, sec) || memcmp(sec, "EFI PART", 8) != 0)
        return -1;
    uint64_t table = get64(sec + 72);
    uint32_t entries = get32(sec + 80), size = get32(sec + 84);
    if (size < 128 || size > SECTOR_SIZE || SECTOR_SIZE % size || (uint32_t)index >= entries)
        return -1;
    uint32_t per = SECTOR_SIZE / size;
    if (blk_read(table + (uint64_t)index / per, 1, sec))
        return -1;
    const uint8_t *e = sec + (index % per) * size;
    static const uint8_t none[16];
    if (memcmp(e, none, 16) == 0)
        return -1;
    memset(out, 0, sizeof *out);
    out->start = get64(e + 32);
    uint64_t last = get64(e + 40);
    out->count = last >= out->start ? last - out->start + 1 : 0;
    out->efi = memcmp(e, esp_type, 16) == 0;
    for (int i = 0; i < 36; i++) {
        uint16_t c = (uint16_t)(e[56 + i * 2] | e[57 + i * 2] << 8);
        if (!c)
            break;
        out->name[i] = c < 128 ? (char)c : '?';
    }
    return 0;
}

int gpt_present(void) {
    uint8_t sec[SECTOR_SIZE];
    return blk_present() && blk_read(1, 1, sec) == 0 && memcmp(sec, "EFI PART", 8) == 0;
}

static void header(uint8_t *h, uint64_t current, uint64_t backup, uint64_t table, uint64_t disk_sectors,
                   const uint8_t guid[16], uint32_t table_crc) {
    memset(h, 0, SECTOR_SIZE);
    memcpy(h, "EFI PART", 8);
    put32(h + 8, 0x00010000);
    put32(h + 12, 92);
    put64(h + 24, current);
    put64(h + 32, backup);
    put64(h + 40, 2 + TABLE_SECTORS);
    put64(h + 48, disk_sectors - 2 - TABLE_SECTORS);
    memcpy(h + 56, guid, 16);
    put64(h + 72, table);
    put32(h + 80, ENTRIES);
    put32(h + 84, ENTRY_SIZE);
    put32(h + 88, table_crc);
    put32(h + 16, crc32(h, 92));
}

int gpt_write_single(uint64_t disk_sectors, const char *name, uint64_t *start, uint64_t *count) {
    if (disk_sectors < GPT_FIRST_LBA + 70000)
        return -1;
    uint8_t *table = kzalloc(TABLE_SECTORS * SECTOR_SIZE);
    if (!table)
        return -1;
    uint64_t last_usable = disk_sectors - 2 - TABLE_SECTORS;
    uint64_t first = GPT_FIRST_LBA;
    uint64_t last = (last_usable + 1) / GPT_FIRST_LBA * GPT_FIRST_LBA - 1;
    memcpy(table, esp_type, 16);
    random_guid(table + 16);
    put64(table + 32, first);
    put64(table + 40, last);
    for (int i = 0; name[i] && i < 36; i++)
        put16(table + 56 + i * 2, (uint8_t)name[i]);
    uint32_t table_crc = crc32(table, TABLE_SECTORS * SECTOR_SIZE);
    uint8_t guid[16], sec[SECTOR_SIZE];
    random_guid(guid);

    memset(sec, 0, sizeof sec);
    uint8_t *e = sec + 446;
    e[1] = 0x00; e[2] = 0x02; e[3] = 0x00;
    e[4] = 0xEE;
    e[5] = 0xFF; e[6] = 0xFF; e[7] = 0xFF;
    put32(e + 8, 1);
    put32(e + 12, disk_sectors - 1 > 0xFFFFFFFF ? 0xFFFFFFFF : (uint32_t)(disk_sectors - 1));
    sec[510] = 0x55;
    sec[511] = 0xAA;
    int r = blk_write(0, 1, sec);
    header(sec, 1, disk_sectors - 1, 2, disk_sectors, guid, table_crc);
    r |= blk_write(1, 1, sec);
    r |= blk_write(2, TABLE_SECTORS, table);
    r |= blk_write(disk_sectors - 1 - TABLE_SECTORS, TABLE_SECTORS, table);
    header(sec, disk_sectors - 1, 1, disk_sectors - 1 - TABLE_SECTORS, disk_sectors, guid, table_crc);
    r |= blk_write(disk_sectors - 1, 1, sec);
    kfree(table);
    *start = first;
    *count = last - first + 1;
    return r ? -1 : 0;
}
