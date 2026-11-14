#pragma once

#include <stdint.h>

#define SHA256_INPUT_MAX 128

void sha256(const void *data, uint64_t len, uint8_t out[32]);
void sha256_hex(const uint8_t *in, int n, char *out);
void sha256_derive(const char *salt, const char *pass, char *out);
