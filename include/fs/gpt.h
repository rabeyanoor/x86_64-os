#pragma once

#include <stdint.h>

#define GPT_FIRST_LBA 2048

uint32_t crc32(const void *data, uint64_t len);
int gpt_first_partition(uint64_t *start, uint64_t *count);

struct gpt_part {
    uint64_t start, count;
    int efi;
    char name[37];
};

int gpt_partition(int index, struct gpt_part *out);
int gpt_present(void);
int gpt_write_single(uint64_t disk_sectors, const char *name, uint64_t *start, uint64_t *count);
