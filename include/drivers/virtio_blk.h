#pragma once

#include <stdint.h>

#define SECTOR_SIZE 512
#define MAX_DISKS   4

struct disk {
    char name[8];
    char model[41];
    const char *bus;
    uint64_t sectors;
    int (*read)(struct disk *d, uint64_t lba, uint32_t count, void *buf);
    int (*write)(struct disk *d, uint64_t lba, uint32_t count, const void *buf);
    void *ctx;
};

int blk_init(void);
int blk_register(struct disk *d);
int blk_count(void);
struct disk *blk_get(int index);
int blk_present(void);
uint64_t blk_sectors(void);
const char *blk_model(void);
const char *blk_bus(void);
int blk_read(uint64_t lba, uint32_t count, void *buf);
int blk_write(uint64_t lba, uint32_t count, const void *buf);

int virtio_blk_probe(void);
int ahci_probe(void);
int nvme_probe(void);
