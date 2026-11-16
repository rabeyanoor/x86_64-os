#pragma once

#include <stdint.h>

#define IMAGE_MAX_SIDE 4096

struct image {
    int w, h;
    uint32_t *px;
};

int image_load(const char *path, struct image *out, char *error, int size);
void image_free(struct image *img);
int image_save_bmp(const char *path, const uint32_t *px, int w, int h, uint32_t uid);
int image_is_supported(const char *name);
int64_t inflate_zlib(const uint8_t *src, uint64_t len, uint8_t *out, uint64_t max);
