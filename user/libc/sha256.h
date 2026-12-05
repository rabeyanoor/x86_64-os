#pragma once

#include <stdint.h>

#define SHA256_INPUT_MAX 128

void sha256(const void *data, uint64_t len, uint8_t out[32]);
void sha256_hex(const uint8_t *in, int n, char *out);
void sha256_derive(const char *salt, const char *pass, char *out);

struct sha256_ctx {
    uint32_t h[8];
    uint64_t len;
    uint32_t used;
    uint8_t buf[64];
};

void sha256_init(struct sha256_ctx *c);
void sha256_update(struct sha256_ctx *c, const void *data, uint64_t len);
void sha256_final(struct sha256_ctx *c, uint8_t out[32]);
