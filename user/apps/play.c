#include <libc.h>

#define RATE 48000
#define FRAMES 2048

static int16_t out[FRAMES * 2];

static int sine(int deg) {
    deg %= 360;
    int sign = 1;
    if (deg >= 180) {
        deg -= 180;
        sign = -1;
    }
    int p = deg * (180 - deg);
    return sign * (4 * p * 32767 / (40500 - p));
}

static int tone(int fd, int hz, int ms, int volume) {
    uint64_t total = (uint64_t)RATE * (uint64_t)ms / 1000, done = 0;
    uint64_t phase = 0;
    while (done < total) {
        int n = total - done > FRAMES ? FRAMES : (int)(total - done);
        for (int i = 0; i < n; i++) {
            int deg = (int)(phase * 360 / RATE);
            int v = sine(deg) * volume / 100;
            out[i * 2] = out[i * 2 + 1] = (int16_t)v;
            phase = (phase + (uint64_t)hz) % RATE;
        }
        if (write(fd, out, (uint64_t)n * 4) < 0)
            return -1;
        done += (uint64_t)n;
    }
    return 0;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static int wav(int fd, const char *path) {
    int in = open(path, O_READ);
    if (in < 0) {
        printf("play: cannot open %s\n", path);
        return -1;
    }
    uint8_t head[12];
    if (read(in, head, 12) != 12 || memcmp(head, "RIFF", 4) || memcmp(head + 8, "WAVE", 4)) {
        printf("play: %s is not a WAV file\n", path);
        close(in);
        return -1;
    }
    int channels = 0, rate = 0, bits = 0;
    uint32_t data = 0;
    uint8_t ch[8];
    while (read(in, ch, 8) == 8) {
        uint32_t size = le32(ch + 4);
        if (!memcmp(ch, "fmt ", 4)) {
            uint8_t fmt[40];
            uint32_t want = size < sizeof fmt ? size : sizeof fmt;
            if (read(in, fmt, want) != (int64_t)want)
                break;
            for (uint32_t skip = want; skip < size; skip++)
                read(in, ch, 1);
            if (le16(fmt) != 1) {
                printf("play: only plain PCM WAV files are supported\n");
                close(in);
                return -1;
            }
            channels = le16(fmt + 2);
            rate = (int)le32(fmt + 4);
            bits = le16(fmt + 14);
        } else if (!memcmp(ch, "data", 4)) {
            data = size;
            break;
        } else {
            for (uint32_t skip = 0; skip < size + (size & 1); skip++)
                read(in, ch, 1);
        }
    }
    if (!data || !rate || (channels != 1 && channels != 2) || (bits != 8 && bits != 16)) {
        printf("play: unsupported WAV layout\n");
        close(in);
        return -1;
    }
    printf("play: %s, %d Hz, %d-bit, %s\n", path, rate, bits, channels == 2 ? "stereo" : "mono");
    int frame = channels * bits / 8;
    static uint8_t src[FRAMES * 4];
    uint64_t pos = 0, avail = 0, base = 0;
    uint32_t frames = data / (uint32_t)frame;
    int n = 0;
    for (;;) {
        uint64_t want = pos * (uint64_t)rate / RATE;
        if (want >= frames)
            break;
        while (want >= base + avail) {
            base += avail;
            uint64_t left = (uint64_t)frames - base;
            uint64_t take = left < FRAMES ? left : FRAMES;
            if (take == 0 || read(in, src, take * (uint64_t)frame) != (int64_t)(take * (uint64_t)frame)) {
                avail = 0;
                break;
            }
            avail = take;
        }
        if (want >= base + avail)
            break;
        const uint8_t *p = src + (want - base) * (uint64_t)frame;
        int l, r;
        if (bits == 16) {
            l = (int16_t)le16(p);
            r = channels == 2 ? (int16_t)le16(p + 2) : l;
        } else {
            l = ((int)p[0] - 128) << 8;
            r = channels == 2 ? ((int)p[1] - 128) << 8 : l;
        }
        out[n * 2] = (int16_t)l;
        out[n * 2 + 1] = (int16_t)r;
        pos++;
        if (++n == FRAMES) {
            write(fd, out, (uint64_t)n * 4);
            n = 0;
        }
    }
    if (n)
        write(fd, out, (uint64_t)n * 4);
    close(in);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        printf("usage: play FILE.wav | play --tone HZ MS\n");
        return 1;
    }
    int fd = open("/dev/audio", O_WRITE);
    if (fd < 0) {
        printf("play: no sound device\n");
        return 1;
    }
    int rc;
    if (strcmp(argv[1], "--tone") == 0) {
        int hz = argc >= 3 ? atoi(argv[2]) : 440, ms = argc >= 4 ? atoi(argv[3]) : 500;
        if (hz < 20 || hz > 20000 || ms < 1 || ms > 60000) {
            printf("play: tone must be 20-20000 Hz and 1-60000 ms\n");
            close(fd);
            return 1;
        }
        printf("play: %d Hz tone for %d ms\n", hz, ms);
        rc = tone(fd, hz, ms, 50);
    } else {
        rc = wav(fd, argv[1]);
    }
    close(fd);
    return rc ? 1 : 0;
}
