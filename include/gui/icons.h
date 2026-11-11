#pragma once

#include <stdint.h>

#define ICON_SIZE 32
#define ICON_TRANSPARENT 0xFF000000u

struct icon {
    const char *name;
    const uint32_t *px;
};

extern const struct icon icons[];
const uint32_t *icon_find(const char *name);
