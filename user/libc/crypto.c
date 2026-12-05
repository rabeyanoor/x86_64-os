#include "crypto.h"
#include "sha256.h"

#define copy __builtin_memcpy
#define fill __builtin_memset

void hmac_sha256(const uint8_t *key, uint64_t key_len, const uint8_t *msg, uint64_t len, uint8_t out[32]) {
    uint8_t k[64], pad[64], inner[32];
    fill(k, 0, sizeof k);
    if (key_len > 64)
        sha256(key, key_len, k);
    else
        copy(k, key, key_len);
    struct sha256_ctx c;
    for (int i = 0; i < 64; i++)
        pad[i] = k[i] ^ 0x36;
    sha256_init(&c);
    sha256_update(&c, pad, 64);
    sha256_update(&c, msg, len);
    sha256_final(&c, inner);
    for (int i = 0; i < 64; i++)
        pad[i] = k[i] ^ 0x5c;
    sha256_init(&c);
    sha256_update(&c, pad, 64);
    sha256_update(&c, inner, 32);
    sha256_final(&c, out);
}

void hkdf_extract(const uint8_t *salt, uint64_t salt_len, const uint8_t *ikm, uint64_t ikm_len, uint8_t out[32]) {
    uint8_t zero[32];
    fill(zero, 0, sizeof zero);
    if (!salt_len) {
        salt = zero;
        salt_len = 32;
    }
    hmac_sha256(salt, salt_len, ikm, ikm_len, out);
}

void hkdf_expand_label(const uint8_t secret[32], const char *label, const uint8_t *ctx, int ctx_len, uint8_t *out,
                       int len) {
    uint8_t info[128];
    int label_len = 0;
    while (label[label_len])
        label_len++;
    int n = 0;
    info[n++] = (uint8_t)(len >> 8);
    info[n++] = (uint8_t)len;
    info[n++] = (uint8_t)(6 + label_len);
    copy(info + n, "tls13 ", 6);
    n += 6;
    copy(info + n, label, (uint64_t)label_len);
    n += label_len;
    info[n++] = (uint8_t)ctx_len;
    copy(info + n, ctx, (uint64_t)ctx_len);
    n += ctx_len;
    uint8_t t[32], block[32 + 128 + 1];
    int done = 0, tlen = 0;
    for (uint8_t counter = 1; done < len; counter++) {
        copy(block, t, (uint64_t)tlen);
        copy(block + tlen, info, (uint64_t)n);
        block[tlen + n] = counter;
        hmac_sha256(secret, 32, block, (uint64_t)(tlen + n + 1), t);
        tlen = 32;
        int take = len - done < 32 ? len - done : 32;
        copy(out + done, t, (uint64_t)take);
        done += take;
    }
}

typedef int64_t gf[16];

static const gf k121665 = { 0xDB41, 1 };

static void carry(gf o) {
    for (int i = 0; i < 16; i++) {
        o[i] += (int64_t)1 << 16;
        int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * ((int64_t)1 << 16);
    }
}

static void swap_if(gf p, gf q, int b) {
    int64_t mask = ~((int64_t)b - 1);
    for (int i = 0; i < 16; i++) {
        int64_t t = mask & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void pack(uint8_t *o, const gf n) {
    gf m, t;
    for (int i = 0; i < 16; i++)
        t[i] = n[i];
    carry(t);
    carry(t);
    carry(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        swap_if(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) {
        o[2 * i] = (uint8_t)(t[i] & 0xff);
        o[2 * i + 1] = (uint8_t)(t[i] >> 8);
    }
}

static void unpack(gf o, const uint8_t *n) {
    for (int i = 0; i < 16; i++)
        o[i] = n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

static void add(gf o, const gf a, const gf b) {
    for (int i = 0; i < 16; i++)
        o[i] = a[i] + b[i];
}

static void sub(gf o, const gf a, const gf b) {
    for (int i = 0; i < 16; i++)
        o[i] = a[i] - b[i];
}

static void mul(gf o, const gf a, const gf b) {
    int64_t t[31];
    for (int i = 0; i < 31; i++)
        t[i] = 0;
    for (int i = 0; i < 16; i++)
        for (int j = 0; j < 16; j++)
            t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++)
        t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++)
        o[i] = t[i];
    carry(o);
    carry(o);
}

static void square(gf o, const gf a) {
    mul(o, a, a);
}

static void invert(gf o, const gf in) {
    gf c;
    for (int a = 0; a < 16; a++)
        c[a] = in[a];
    for (int a = 253; a >= 0; a--) {
        square(c, c);
        if (a != 2 && a != 4)
            mul(c, c, in);
    }
    for (int a = 0; a < 16; a++)
        o[a] = c[a];
}

void x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]) {
    uint8_t z[32];
    int64_t x[80];
    gf a, b, c, d, e, f;
    for (int i = 0; i < 31; i++)
        z[i] = scalar[i];
    z[31] = (uint8_t)((scalar[31] & 127) | 64);
    z[0] &= 248;
    unpack(x, point);
    for (int i = 0; i < 16; i++) {
        b[i] = x[i];
        d[i] = a[i] = c[i] = 0;
    }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        swap_if(a, b, r);
        swap_if(c, d, r);
        add(e, a, c);
        sub(a, a, c);
        add(c, b, d);
        sub(b, b, d);
        square(d, e);
        square(f, a);
        mul(a, c, a);
        mul(c, b, e);
        add(e, a, c);
        sub(a, a, c);
        square(b, a);
        sub(c, d, f);
        mul(a, c, k121665);
        add(a, a, d);
        mul(c, c, a);
        mul(a, d, f);
        mul(d, b, x);
        square(b, e);
        swap_if(a, b, r);
        swap_if(c, d, r);
    }
    for (int i = 0; i < 16; i++) {
        x[i + 16] = a[i];
        x[i + 32] = c[i];
    }
    invert(x + 32, x + 32);
    mul(x + 16, x + 16, x + 32);
    pack(out, x + 16);
}

static const uint8_t sbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};

static uint8_t xtime(uint8_t x) {
    return (uint8_t)((x << 1) ^ ((x >> 7) * 0x1b));
}

static void aes_expand(struct aes_gcm *g, const uint8_t key[16]) {
    uint8_t *w = g->round;
    copy(w, key, 16);
    uint8_t rcon = 1;
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4] = { w[i - 4], w[i - 3], w[i - 2], w[i - 1] };
        if (i % 16 == 0) {
            uint8_t first = t[0];
            t[0] = (uint8_t)(sbox[t[1]] ^ rcon);
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[first];
            rcon = xtime(rcon);
        }
        for (int k = 0; k < 4; k++)
            w[i + k] = w[i - 16 + k] ^ t[k];
    }
}

static void aes_block(const struct aes_gcm *g, const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16];
    for (int i = 0; i < 16; i++)
        s[i] = in[i] ^ g->round[i];
    for (int r = 1; r <= 10; r++) {
        uint8_t t[16];
        for (int i = 0; i < 16; i++)
            t[i] = sbox[s[(i + 4 * (i % 4)) % 16]];
        if (r < 10) {
            for (int c = 0; c < 4; c++) {
                uint8_t *col = t + 4 * c;
                uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3], all = a0 ^ a1 ^ a2 ^ a3;
                col[0] ^= all ^ xtime(a0 ^ a1);
                col[1] ^= all ^ xtime(a1 ^ a2);
                col[2] ^= all ^ xtime(a2 ^ a3);
                col[3] ^= all ^ xtime(a3 ^ a0);
            }
        }
        for (int i = 0; i < 16; i++)
            s[i] = t[i] ^ g->round[16 * r + i];
    }
    copy(out, s, 16);
}

static uint64_t load64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; i++)
        v = v << 8 | p[i];
    return v;
}

static void store64(uint8_t *p, uint64_t v) {
    for (int i = 7; i >= 0; i--) {
        p[i] = (uint8_t)v;
        v >>= 8;
    }
}

static const uint64_t last4[16] = {
    0x0000, 0x1c20, 0x3840, 0x2460, 0x7080, 0x6ca0, 0x48c0, 0x54e0,
    0xe100, 0xfd20, 0xd940, 0xc560, 0x9180, 0x8da0, 0xa9c0, 0xb5e0,
};

void aes_gcm_init(struct aes_gcm *g, const uint8_t key[16]) {
    aes_expand(g, key);
    uint8_t h[16];
    fill(h, 0, 16);
    aes_block(g, h, h);
    uint64_t vh = load64(h), vl = load64(h + 8);
    g->hl[8] = vl;
    g->hh[8] = vh;
    for (int i = 4; i > 0; i >>= 1) {
        uint64_t t = (vl & 1) * 0xe1000000ULL;
        vl = (vh << 63) | (vl >> 1);
        vh = (vh >> 1) ^ (t << 32);
        g->hl[i] = vl;
        g->hh[i] = vh;
    }
    for (int i = 2; i < 16; i <<= 1)
        for (int j = 1; j < i; j++) {
            g->hh[i + j] = g->hh[i] ^ g->hh[j];
            g->hl[i + j] = g->hl[i] ^ g->hl[j];
        }
    g->hh[0] = g->hl[0] = 0;
}

static void ghash_mul(const struct aes_gcm *g, uint8_t x[16]) {
    uint8_t lo = x[15] & 0xf;
    uint64_t zh = g->hh[lo], zl = g->hl[lo];
    for (int i = 15; i >= 0; i--) {
        lo = x[i] & 0xf;
        uint8_t hi = x[i] >> 4;
        if (i != 15) {
            uint8_t rem = (uint8_t)(zl & 0xf);
            zl = (zh << 60) | (zl >> 4);
            zh = (zh >> 4) ^ (last4[rem] << 48) ^ g->hh[lo];
            zl ^= g->hl[lo];
        }
        uint8_t rem = (uint8_t)(zl & 0xf);
        zl = (zh << 60) | (zl >> 4);
        zh = (zh >> 4) ^ (last4[rem] << 48) ^ g->hh[hi];
        zl ^= g->hl[hi];
    }
    store64(x, zh);
    store64(x + 8, zl);
}

static void ghash(const struct aes_gcm *g, uint8_t acc[16], const uint8_t *data, uint64_t len) {
    while (len) {
        uint64_t n = len < 16 ? len : 16;
        for (uint64_t i = 0; i < n; i++)
            acc[i] ^= data[i];
        ghash_mul(g, acc);
        data += n;
        len -= n;
    }
}

static void gcm_core(const struct aes_gcm *g, const uint8_t iv[12], const uint8_t *aad, uint64_t aad_len,
                     const uint8_t *in, uint8_t *out, uint64_t len, int encrypt, uint8_t tag[16]) {
    uint8_t counter[16], stream[16], acc[16];
    copy(counter, iv, 12);
    counter[12] = counter[13] = counter[14] = 0;
    counter[15] = 1;
    uint8_t j0[16];
    copy(j0, counter, 16);
    fill(acc, 0, 16);
    ghash(g, acc, aad, aad_len);
    for (uint64_t off = 0; off < len; off += 16) {
        for (int i = 15; i >= 12; i--)
            if (++counter[i])
                break;
        aes_block(g, counter, stream);
        uint64_t n = len - off < 16 ? len - off : 16;
        if (!encrypt)
            ghash(g, acc, in + off, n);
        for (uint64_t i = 0; i < n; i++)
            out[off + i] = in[off + i] ^ stream[i];
        if (encrypt)
            ghash(g, acc, out + off, n);
    }
    uint8_t lengths[16];
    store64(lengths, aad_len * 8);
    store64(lengths + 8, len * 8);
    ghash(g, acc, lengths, 16);
    aes_block(g, j0, stream);
    for (int i = 0; i < 16; i++)
        tag[i] = acc[i] ^ stream[i];
}

void aes_gcm_seal(const struct aes_gcm *g, const uint8_t iv[12], const uint8_t *aad, uint64_t aad_len,
                  const uint8_t *in, uint64_t len, uint8_t *out) {
    gcm_core(g, iv, aad, aad_len, in, out, len, 1, out + len);
}

int aes_gcm_open(const struct aes_gcm *g, const uint8_t iv[12], const uint8_t *aad, uint64_t aad_len,
                 const uint8_t *in, uint64_t len, uint8_t *out) {
    if (len < 16)
        return -1;
    uint8_t tag[16];
    gcm_core(g, iv, aad, aad_len, in, out, len - 16, 0, tag);
    uint8_t diff = 0;
    for (int i = 0; i < 16; i++)
        diff |= tag[i] ^ in[len - 16 + i];
    return diff ? -1 : 0;
}
