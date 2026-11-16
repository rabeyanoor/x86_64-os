#include <gui/image.h>
#include <fs/vfs.h>
#include <mm/heap.h>
#include <lib/printf.h>
#include <lib/string.h>

#define MAX_FILE (16 * 1024 * 1024)

struct bits {
    const uint8_t *src;
    uint64_t len, pos;
    uint32_t buf;
    int count;
    int err;
};

struct huff {
    uint16_t count[16];
    uint16_t symbol[320];
};

static const uint16_t len_base[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
};
static const uint8_t len_extra[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
};
static const uint16_t dist_base[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
    6145, 8193, 12289, 16385, 24577,
};
static const uint8_t dist_extra[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
};
static const uint8_t clen_order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

static int bit(struct bits *b) {
    if (!b->count) {
        if (b->pos >= b->len) {
            b->err = 1;
            return 0;
        }
        b->buf = b->src[b->pos++];
        b->count = 8;
    }
    int v = (int)(b->buf & 1);
    b->buf >>= 1;
    b->count--;
    return v;
}

static uint32_t take(struct bits *b, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++)
        v |= (uint32_t)bit(b) << i;
    return v;
}

static int build(struct huff *h, const uint8_t *lengths, int n) {
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++)
        h->count[lengths[i]]++;
    h->count[0] = 0;
    uint16_t offs[16];
    int sum = 0;
    for (int i = 0; i < 16; i++) {
        offs[i] = (uint16_t)sum;
        sum += h->count[i];
    }
    for (int i = 0; i < n; i++)
        if (lengths[i])
            h->symbol[offs[lengths[i]]++] = (uint16_t)i;
    return sum ? 0 : -1;
}

static int decode(struct bits *b, const struct huff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
        code |= bit(b);
        int count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    b->err = 1;
    return -1;
}

static int codes(struct bits *b, uint8_t *out, uint64_t max, uint64_t *pos, const struct huff *lit,
                 const struct huff *dist) {
    for (;;) {
        int sym = decode(b, lit);
        if (b->err || sym < 0)
            return -1;
        if (sym < 256) {
            if (*pos >= max)
                return -1;
            out[(*pos)++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29)
                return -1;
            uint32_t len = len_base[sym] + take(b, len_extra[sym]);
            int ds = decode(b, dist);
            if (b->err || ds < 0 || ds >= 30)
                return -1;
            uint32_t d = dist_base[ds] + take(b, dist_extra[ds]);
            if (d > *pos || *pos + len > max)
                return -1;
            for (uint32_t i = 0; i < len; i++, (*pos)++)
                out[*pos] = out[*pos - d];
        }
    }
}

static int dynamic(struct bits *b, struct huff *lit, struct huff *dist) {
    int nlen = (int)take(b, 5) + 257, ndist = (int)take(b, 5) + 1, ncode = (int)take(b, 4) + 4;
    if (nlen > 286 || ndist > 30)
        return -1;
    uint8_t lengths[320];
    memset(lengths, 0, sizeof lengths);
    for (int i = 0; i < ncode; i++)
        lengths[clen_order[i]] = (uint8_t)take(b, 3);
    struct huff lencode;
    if (build(&lencode, lengths, 19))
        return -1;
    int i = 0;
    while (i < nlen + ndist) {
        int sym = decode(b, &lencode);
        if (b->err || sym < 0)
            return -1;
        if (sym < 16) {
            lengths[i++] = (uint8_t)sym;
            continue;
        }
        int repeat, value = 0;
        if (sym == 16) {
            if (i == 0)
                return -1;
            value = lengths[i - 1];
            repeat = 3 + (int)take(b, 2);
        } else if (sym == 17) {
            repeat = 3 + (int)take(b, 3);
        } else {
            repeat = 11 + (int)take(b, 7);
        }
        if (i + repeat > nlen + ndist)
            return -1;
        while (repeat--)
            lengths[i++] = (uint8_t)value;
    }
    if (lengths[256] == 0 || build(lit, lengths, nlen))
        return -1;
    build(dist, lengths + nlen, ndist);
    return 0;
}

int64_t inflate_zlib(const uint8_t *src, uint64_t len, uint8_t *out, uint64_t max) {
    if (len < 2 || (src[0] & 0x0F) != 8 || ((src[0] << 8) | src[1]) % 31 || (src[1] & 0x20))
        return -1;
    struct bits b = { src, len, 2, 0, 0, 0 };
    struct huff lit, dist;
    uint64_t pos = 0;
    int last;
    do {
        last = bit(&b);
        int type = (int)take(&b, 2);
        if (b.err)
            return -1;
        if (type == 0) {
            b.count = 0;
            if (b.pos + 4 > b.len)
                return -1;
            uint32_t n = b.src[b.pos] | b.src[b.pos + 1] << 8, nn = b.src[b.pos + 2] | b.src[b.pos + 3] << 8;
            b.pos += 4;
            if ((n ^ 0xFFFF) != nn || b.pos + n > b.len || pos + n > max)
                return -1;
            memcpy(out + pos, b.src + b.pos, n);
            b.pos += n;
            pos += n;
        } else if (type == 1) {
            uint8_t lengths[320];
            for (int i = 0; i < 288; i++)
                lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            build(&lit, lengths, 288);
            for (int i = 0; i < 30; i++)
                lengths[i] = 5;
            build(&dist, lengths, 30);
            if (codes(&b, out, max, &pos, &lit, &dist))
                return -1;
        } else if (type == 2) {
            if (dynamic(&b, &lit, &dist) || codes(&b, out, max, &pos, &lit, &dist))
                return -1;
        } else {
            return -1;
        }
    } while (!last);
    return (int64_t)pos;
}

static uint8_t *read_all(const char *path, uint64_t *size) {
    struct dirent st;
    if (vfs_stat(path, &st) || st.type != DT_FILE || st.size == 0 || st.size > MAX_FILE)
        return 0;
    uint8_t *data = kmalloc(st.size);
    struct file *f = data ? vfs_open(path, O_READ) : 0;
    if (!f) {
        kfree(data);
        return 0;
    }
    uint64_t got = 0;
    int64_t n;
    while (got < st.size && (n = vfs_read(f, data + got, st.size - got)) > 0)
        got += (uint64_t)n;
    vfs_close(f);
    if (got != st.size) {
        kfree(data);
        return 0;
    }
    *size = got;
    return data;
}

static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t le32(const uint8_t *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int paeth(int a, int b, int c) {
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

static int alloc_image(struct image *img, uint32_t w, uint32_t h) {
    if (!w || !h || w > IMAGE_MAX_SIDE || h > IMAGE_MAX_SIDE)
        return -1;
    img->w = (int)w;
    img->h = (int)h;
    img->px = kmalloc((uint64_t)w * h * 4);
    return img->px ? 0 : -1;
}

static int load_png(const uint8_t *d, uint64_t n, struct image *img, const char **why) {
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    uint32_t w = 0, h = 0, palette[256];
    int depth = 0, type = -1, interlace = 0, colours = 0;
    uint64_t idat_len = 0;
    for (uint64_t off = 8; off + 12 <= n;) {
        uint32_t len = be32(d + off);
        if (off + 12 + len > n)
            break;
        if (memcmp(d + off + 4, "IDAT", 4) == 0)
            idat_len += len;
        off += 12 + len;
    }
    if (memcmp(d, sig, 8) != 0 || !idat_len) {
        *why = "not a PNG file";
        return -1;
    }
    uint8_t *z = kmalloc(idat_len);
    if (!z) {
        *why = "out of memory";
        return -1;
    }
    uint64_t zn = 0;
    for (uint64_t off = 8; off + 12 <= n;) {
        uint32_t len = be32(d + off);
        const uint8_t *body = d + off + 8;
        if (off + 12 + len > n)
            break;
        if (memcmp(d + off + 4, "IHDR", 4) == 0 && len >= 13) {
            w = be32(body);
            h = be32(body + 4);
            depth = body[8];
            type = body[9];
            interlace = body[12];
        } else if (memcmp(d + off + 4, "PLTE", 4) == 0) {
            colours = (int)(len / 3 > 256 ? 256 : len / 3);
            for (int i = 0; i < colours; i++)
                palette[i] = 0xFF000000u | (uint32_t)body[i * 3] << 16 | (uint32_t)body[i * 3 + 1] << 8 | body[i * 3 + 2];
        } else if (memcmp(d + off + 4, "tRNS", 4) == 0 && type == 3) {
            for (uint32_t i = 0; i < len && (int)i < colours; i++)
                palette[i] = (palette[i] & 0xFFFFFF) | (uint32_t)body[i] << 24;
        } else if (memcmp(d + off + 4, "IDAT", 4) == 0) {
            memcpy(z + zn, body, len);
            zn += len;
        }
        off += 12 + len;
    }
    int channels = type == 0 ? 1 : type == 2 ? 3 : type == 3 ? 1 : type == 4 ? 2 : type == 6 ? 4 : 0;
    if (depth != 8 || !channels || interlace || (type == 3 && !colours)) {
        kfree(z);
        *why = "this PNG type is not supported (8-bit, not interlaced only)";
        return -1;
    }
    if (alloc_image(img, w, h)) {
        kfree(z);
        *why = "image too large";
        return -1;
    }
    uint64_t stride = (uint64_t)w * channels, raw_len = (stride + 1) * h;
    uint8_t *raw = kmalloc(raw_len);
    int64_t got = raw ? inflate_zlib(z, zn, raw, raw_len) : -1;
    kfree(z);
    if (got != (int64_t)raw_len) {
        kfree(raw);
        image_free(img);
        *why = "damaged image data";
        return -1;
    }
    uint8_t *prev = 0;
    for (uint32_t y = 0; y < h; y++) {
        uint8_t *row = raw + y * (stride + 1), filter = row[0];
        uint8_t *cur = row + 1;
        for (uint64_t i = 0; i < stride; i++) {
            int a = i >= (uint64_t)channels ? cur[i - channels] : 0, b = prev ? prev[i] : 0;
            int c = prev && i >= (uint64_t)channels ? prev[i - channels] : 0;
            int add = filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 : filter == 4 ? paeth(a, b, c) : 0;
            cur[i] = (uint8_t)(cur[i] + add);
        }
        prev = cur;
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t *p = cur + x * channels;
            uint32_t v;
            if (type == 0)
                v = 0xFF000000u | p[0] * 0x010101u;
            else if (type == 2)
                v = 0xFF000000u | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
            else if (type == 3)
                v = p[0] < colours ? palette[p[0]] : 0xFF000000u;
            else if (type == 4)
                v = (uint32_t)p[1] << 24 | p[0] * 0x010101u;
            else
                v = (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
            img->px[y * w + x] = v;
        }
    }
    kfree(raw);
    return 0;
}

static int load_bmp(const uint8_t *d, uint64_t n, struct image *img, const char **why) {
    if (n < 54 || d[0] != 'B' || d[1] != 'M') {
        *why = "not a BMP file";
        return -1;
    }
    uint32_t off = le32(d + 10), comp = le32(d + 30);
    int32_t w = (int32_t)le32(d + 18), h = (int32_t)le32(d + 22);
    int bpp = d[28] | d[29] << 8;
    int top_down = h < 0;
    if (top_down)
        h = -h;
    if ((bpp != 24 && bpp != 32) || (comp != 0 && comp != 3) || w <= 0) {
        *why = "only 24 and 32-bit uncompressed BMP files are supported";
        return -1;
    }
    uint64_t stride = ((uint64_t)w * (bpp / 8) + 3) & ~3ULL;
    if (off + stride * (uint64_t)h > n || alloc_image(img, (uint32_t)w, (uint32_t)h)) {
        *why = "damaged or too large BMP file";
        return -1;
    }
    for (int y = 0; y < h; y++) {
        const uint8_t *row = d + off + stride * (uint64_t)(top_down ? y : h - 1 - y);
        for (int x = 0; x < w; x++) {
            const uint8_t *p = row + x * (bpp / 8);
            img->px[y * w + x] = 0xFF000000u | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
        }
    }
    return 0;
}

static int ppm_number(const uint8_t *d, uint64_t n, uint64_t *pos) {
    while (*pos < n) {
        if (d[*pos] == '#')
            while (*pos < n && d[*pos] != '\n')
                (*pos)++;
        else if (d[*pos] == ' ' || d[*pos] == '\n' || d[*pos] == '\r' || d[*pos] == '\t')
            (*pos)++;
        else
            break;
    }
    int v = 0, digits = 0;
    while (*pos < n && d[*pos] >= '0' && d[*pos] <= '9' && v < 100000) {
        v = v * 10 + (d[(*pos)++] - '0');
        digits++;
    }
    return digits ? v : -1;
}

static int load_ppm(const uint8_t *d, uint64_t n, struct image *img, const char **why) {
    uint64_t pos = 2;
    int w = ppm_number(d, n, &pos), h = ppm_number(d, n, &pos), max = ppm_number(d, n, &pos);
    pos++;
    if (w <= 0 || h <= 0 || max != 255 || pos + (uint64_t)w * h * 3 > n || alloc_image(img, (uint32_t)w, (uint32_t)h)) {
        *why = "only 8-bit binary PPM (P6) files are supported";
        return -1;
    }
    for (int i = 0; i < w * h; i++, pos += 3)
        img->px[i] = 0xFF000000u | (uint32_t)d[pos] << 16 | (uint32_t)d[pos + 1] << 8 | d[pos + 2];
    return 0;
}

int image_load(const char *path, struct image *out, char *error, int size) {
    out->px = 0;
    out->w = out->h = 0;
    uint64_t n = 0;
    uint8_t *d = read_all(path, &n);
    if (!d) {
        ksnprintf(error, size, "cannot read the file");
        return -1;
    }
    const char *why = "unknown image format";
    int r = -1;
    if (n >= 8 && d[0] == 0x89 && d[1] == 'P')
        r = load_png(d, n, out, &why);
    else if (n >= 2 && d[0] == 'B' && d[1] == 'M')
        r = load_bmp(d, n, out, &why);
    else if (n >= 2 && d[0] == 'P' && d[1] == '6')
        r = load_ppm(d, n, out, &why);
    kfree(d);
    if (r)
        ksnprintf(error, size, "%s", why);
    return r;
}

void image_free(struct image *img) {
    kfree(img->px);
    img->px = 0;
}

static void put32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

int image_save_bmp(const char *path, const uint32_t *px, int w, int h, uint32_t uid) {
    uint64_t stride = ((uint64_t)w * 3 + 3) & ~3ULL, size = 54 + stride * h;
    uint8_t *data = kzalloc(size);
    if (!data)
        return -ENOMEM;
    data[0] = 'B';
    data[1] = 'M';
    put32le(data + 2, (uint32_t)size);
    put32le(data + 10, 54);
    put32le(data + 14, 40);
    put32le(data + 18, (uint32_t)w);
    put32le(data + 22, (uint32_t)h);
    data[26] = 1;
    data[28] = 24;
    put32le(data + 34, (uint32_t)(stride * h));
    for (int y = 0; y < h; y++) {
        uint8_t *row = data + 54 + stride * (uint64_t)(h - 1 - y);
        for (int x = 0; x < w; x++) {
            uint32_t c = px[y * w + x];
            row[x * 3] = (uint8_t)c;
            row[x * 3 + 1] = (uint8_t)(c >> 8);
            row[x * 3 + 2] = (uint8_t)(c >> 16);
        }
    }
    struct file *f;
    int r = vfs_open_as(path, O_CREATE | O_TRUNC | O_WRITE, uid, &f);
    if (r == 0) {
        r = vfs_write(f, data, size) == (int64_t)size ? 0 : -EIO;
        vfs_close(f);
    }
    kfree(data);
    return r;
}

static int ends_with(const char *s, const char *tail) {
    uint64_t n = strlen(s), m = strlen(tail);
    if (n < m)
        return 0;
    for (uint64_t i = 0; i < m; i++) {
        char a = s[n - m + i];
        if ((a >= 'A' && a <= 'Z' ? a + 32 : a) != tail[i])
            return 0;
    }
    return 1;
}

int image_is_supported(const char *name) {
    return ends_with(name, ".png") || ends_with(name, ".bmp") || ends_with(name, ".ppm");
}
