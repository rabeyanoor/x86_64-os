#pragma once

#include <stdint.h>

struct elf_info {
    uint64_t entry, top;
    uint64_t phdr;
    int phnum;
    int native;
};

int elf_load(uint64_t *pml4, const uint8_t *image, uint64_t size, struct elf_info *out);
