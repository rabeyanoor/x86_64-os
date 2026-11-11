#pragma once

#include <stdint.h>

#define SECTOR_SIZE 512

int blk_init(void);
int blk_present(void);
uint64_t blk_sectors(void);
int blk_read(uint64_t lba, uint32_t count, void *buf);
int blk_write(uint64_t lba, uint32_t count, const void *buf);
