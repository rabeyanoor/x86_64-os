#pragma once

#include <stdint.h>

struct aes_gcm {
    uint8_t round[176];
    uint64_t hl[16], hh[16];
};

void hmac_sha256(const uint8_t *key, uint64_t key_len, const uint8_t *msg, uint64_t len, uint8_t out[32]);
void hkdf_extract(const uint8_t *salt, uint64_t salt_len, const uint8_t *ikm, uint64_t ikm_len, uint8_t out[32]);
void hkdf_expand_label(const uint8_t secret[32], const char *label, const uint8_t *ctx, int ctx_len, uint8_t *out,
                       int len);
void x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]);
void aes_gcm_init(struct aes_gcm *g, const uint8_t key[16]);
void aes_gcm_seal(const struct aes_gcm *g, const uint8_t iv[12], const uint8_t *aad, uint64_t aad_len,
                  const uint8_t *in, uint64_t len, uint8_t *out);
int aes_gcm_open(const struct aes_gcm *g, const uint8_t iv[12], const uint8_t *aad, uint64_t aad_len,
                 const uint8_t *in, uint64_t len, uint8_t *out);
