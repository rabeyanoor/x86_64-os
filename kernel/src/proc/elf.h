#pragma once

#include <stdint.h>

int elf_load(uint64_t *pml4, const uint8_t *image, uint64_t size, uint64_t *entry, uint64_t *top);
