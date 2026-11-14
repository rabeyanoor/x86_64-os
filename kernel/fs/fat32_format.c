#include <fs/fat32.h>
#include <drivers/virtio_blk.h>
#include <mm/heap.h>
#include <lib/string.h>

#define RESERVED 32
#define NFATS    2
#define CHUNK    64

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }

static int zero_range(uint64_t lba, uint64_t count) {
    uint8_t *z = kzalloc(CHUNK * SECTOR_SIZE);
    if (!z)
        return -1;
    int r = 0;
    while (count && !r) {
        uint32_t n = count > CHUNK ? CHUNK : (uint32_t)count;
        r = blk_write(lba, n, z);
        lba += n;
        count -= n;
    }
    kfree(z);
    return r;
}

int fat_format(uint64_t start, uint64_t sectors, const char *label) {
    uint32_t spc = sectors <= 532480 ? 1 : sectors <= 16777216 ? 8 : sectors <= 33554432 ? 16 : 32;
    uint64_t tmp1 = sectors - RESERVED, tmp2 = (256ULL * spc + NFATS) / 2;
    uint32_t fatsz = (uint32_t)((tmp1 + tmp2 - 1) / tmp2);
    uint64_t data = RESERVED + (uint64_t)NFATS * fatsz;
    uint64_t clusters = (sectors - data) / spc;
    if (sectors > 0xFFFFFFFFULL || clusters < 65525)
        return -1;

    uint8_t bs[SECTOR_SIZE];
    memset(bs, 0, sizeof bs);
    bs[0] = 0xEB; bs[1] = 0x58; bs[2] = 0x90;
    memcpy(bs + 3, "X86_64OS", 8);
    put16(bs + 11, SECTOR_SIZE);
    bs[13] = (uint8_t)spc;
    put16(bs + 14, RESERVED);
    bs[16] = NFATS;
    bs[21] = 0xF8;
    put16(bs + 24, 63);
    put16(bs + 26, 255);
    put32(bs + 28, (uint32_t)start);
    put32(bs + 32, (uint32_t)sectors);
    put32(bs + 36, fatsz);
    put32(bs + 44, 2);
    put16(bs + 48, 1);
    put16(bs + 50, 6);
    bs[64] = 0x80;
    bs[66] = 0x29;
    uint32_t lo, hi;
    asm volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    put32(bs + 67, lo ^ hi);
    memset(bs + 71, ' ', 11);
    for (int i = 0; label[i] && i < 11; i++)
        bs[71 + i] = (uint8_t)(label[i] >= 'a' && label[i] <= 'z' ? label[i] - 32 : label[i]);
    memcpy(bs + 82, "FAT32   ", 8);
    bs[510] = 0x55;
    bs[511] = 0xAA;

    uint8_t info[SECTOR_SIZE];
    memset(info, 0, sizeof info);
    put32(info, 0x41615252);
    put32(info + 484, 0x61417272);
    put32(info + 488, (uint32_t)(clusters - 1));
    put32(info + 492, 3);
    put32(info + 508, 0xAA550000);

    int r = zero_range(start, RESERVED);
    r |= blk_write(start, 1, bs) | blk_write(start + 1, 1, info);
    r |= blk_write(start + 6, 1, bs) | blk_write(start + 7, 1, info);
    for (int f = 0; f < NFATS && !r; f++) {
        uint64_t fat_lba = start + RESERVED + (uint64_t)f * fatsz;
        r |= zero_range(fat_lba, fatsz);
        uint8_t first[SECTOR_SIZE];
        memset(first, 0, sizeof first);
        put32(first, 0x0FFFFFF8);
        put32(first + 4, 0x0FFFFFFF);
        put32(first + 8, 0x0FFFFFFF);
        r |= blk_write(fat_lba, 1, first);
    }
    r |= zero_range(start + data, spc);
    uint8_t root[SECTOR_SIZE];
    memset(root, 0, sizeof root);
    memcpy(root, bs + 71, 11);
    root[11] = 0x08;
    r |= blk_write(start + data, 1, root);
    return r ? -1 : 0;
}
