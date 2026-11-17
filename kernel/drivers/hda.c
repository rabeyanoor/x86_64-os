#include <drivers/sound.h>
#include <drivers/pci.h>
#include <drivers/timer.h>
#include <fs/devfs.h>
#include <fs/vfs.h>
#include <mm/mmio.h>
#include <mm/pmm.h>
#include <process/scheduler.h>
#include <sync/sync.h>
#include <lib/string.h>
#include <kernel/printk.h>
#include <uapi/abi.h>

#define GCAP      0x00
#define GCTL      0x08
#define STATESTS  0x0E
#define INTCTL    0x20
#define CORBLBASE 0x40
#define CORBUBASE 0x44
#define CORBWP    0x48
#define CORBRP    0x4A
#define CORBCTL   0x4C
#define CORBSIZE  0x4E
#define RIRBLBASE 0x50
#define RIRBUBASE 0x54
#define RIRBWP    0x58
#define RINTCNT   0x5A
#define RIRBCTL   0x5C
#define RIRBSTS   0x5D
#define RIRBSIZE  0x5E

#define SD_CTL   0x00
#define SD_STS   0x03
#define SD_LPIB  0x04
#define SD_CBL   0x08
#define SD_LVI   0x0C
#define SD_FMT   0x12
#define SD_BDPL  0x18
#define SD_BDPU  0x1C

#define PERIOD  (16 * 1024)
#define PERIODS 4
#define RING    (PERIOD * PERIODS)
#define FORMAT  0x0011
#define STREAM  1
#define MAX_PATH 6

struct bdl {
    uint64_t addr;
    uint32_t len;
    uint32_t ioc;
};

static volatile uint8_t *regs;
static volatile uint8_t *sd;
static uint32_t *corb;
static volatile uint64_t *rirb;
static uint64_t corb_phys, rirb_phys;
static int rirb_rp;
static int codec;
static int dac, pin, path[MAX_PATH], path_len;
static uint8_t *ring;
static uint64_t ring_phys;
static struct bdl *bdl;
static uint64_t bdl_phys;
static int running;
static uint64_t written, played, last_lpib, last_activity;
static mutex_t lock;
static struct sound_info info;

static uint16_t rd16(volatile uint8_t *b, uint32_t o) { return *(volatile uint16_t *)(b + o); }
static uint32_t rd32(volatile uint8_t *b, uint32_t o) { return *(volatile uint32_t *)(b + o); }
static void wr8(volatile uint8_t *b, uint32_t o, uint8_t v) { *(volatile uint8_t *)(b + o) = v; }
static void wr16(volatile uint8_t *b, uint32_t o, uint16_t v) { *(volatile uint16_t *)(b + o) = v; }
static void wr32(volatile uint8_t *b, uint32_t o, uint32_t v) { *(volatile uint32_t *)(b + o) = v; }

static int send(int nid, uint32_t payload, uint32_t *out) {
    uint16_t wp = (uint16_t)((rd16(regs, CORBWP) + 1) & 0xFF);
    corb[wp] = (uint32_t)codec << 28 | (uint32_t)nid << 20 | (payload & 0xFFFFF);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    wr16(regs, CORBWP, wp);
    uint64_t end = uptime_ms() + 200;
    while (uptime_ms() < end) {
        int hw = rd16(regs, RIRBWP) & 0xFF;
        if (hw != rirb_rp) {
            rirb_rp = (rirb_rp + 1) & 0xFF;
            if (out)
                *out = (uint32_t)rirb[rirb_rp];
            wr8(regs, RIRBSTS, 0x05);
            return 0;
        }
        asm volatile ("pause");
    }
    return -1;
}

static uint32_t get(int nid, uint32_t verb, uint32_t arg) {
    uint32_t r = 0;
    if (send(nid, verb << 8 | arg, &r))
        return 0;
    return r;
}

static void set(int nid, uint32_t verb, uint32_t arg) {
    send(nid, verb << 8 | arg, 0);
}

static void set4(int nid, uint32_t verb, uint32_t arg) {
    send(nid, verb << 16 | arg, 0);
}

static uint32_t param(int nid, int id) {
    return get(nid, 0xF00, (uint32_t)id);
}

static int widget_type(int nid) {
    return (int)((param(nid, 0x09) >> 20) & 0xF);
}

static int connections(int nid, int *out, int max) {
    uint32_t len = param(nid, 0x0E);
    int n = (int)(len & 0x7F), lng = (len >> 7) & 1, got = 0;
    for (int i = 0; i < n && got < max; i += lng ? 2 : 4) {
        uint32_t r = get(nid, 0xF02, (uint32_t)i);
        for (int k = 0; k < (lng ? 2 : 4) && i + k < n && got < max; k++)
            out[got++] = (int)(lng ? (r >> (16 * k)) & 0xFFFF : (r >> (8 * k)) & 0xFF);
    }
    return got;
}

static int find_dac(int nid, int depth) {
    if (depth >= MAX_PATH)
        return 0;
    int type = widget_type(nid);
    path[depth] = nid;
    if (type == 0) {
        path_len = depth + 1;
        return nid;
    }
    if (depth > 0 && type != 2 && type != 3)
        return 0;
    int conn[16];
    int n = connections(nid, conn, 16);
    for (int i = 0; i < n; i++) {
        int found = find_dac(conn[i], depth + 1);
        if (found) {
            if (type != 2 && n > 1)
                set(nid, 0x701, (uint32_t)i);
            return found;
        }
    }
    return 0;
}

static int pin_rank(uint32_t config) {
    if ((config >> 30) == 1)
        return 0;
    int device = (int)((config >> 20) & 0xF);
    return device == 1 ? 3 : device == 2 ? 2 : device == 0 ? 1 : 0;
}

static void unmute(int nid, int volume) {
    uint32_t caps = param(nid, 0x09);
    if (caps & (1u << 2)) {
        uint32_t amp = param(nid, 0x12);
        if (!amp)
            amp = param(1, 0x12);
        int offset = (int)(amp & 0x7F);
        int gain = volume >= 100 ? offset : offset * volume / 100;
        set4(nid, 0x3, 0xB000u | (volume ? (uint32_t)gain : 0x80u));
    }
    if (caps & (1u << 1))
        for (int i = 0; i < 4; i++)
            set4(nid, 0x3, 0x7000u | (uint32_t)i << 8 | (uint32_t)(param(nid, 0x0D) & 0x7F));
}

static void apply_volume(void) {
    for (int i = 0; i < path_len; i++)
        unmute(path[i], info.muted ? 0 : info.volume);
}

static int setup_codec(void) {
    int afg = 0;
    uint32_t sub = param(0, 0x04);
    int start = (int)((sub >> 16) & 0xFF), count = (int)(sub & 0xFF);
    for (int n = start; n < start + count; n++)
        if ((param(n, 0x05) & 0xFF) == 1)
            afg = n;
    if (!afg)
        return -1;
    set(afg, 0x705, 0);
    sleep(10);
    sub = param(afg, 0x04);
    start = (int)((sub >> 16) & 0xFF);
    count = (int)(sub & 0xFF);
    int best = 0, best_rank = 0;
    for (int n = start; n < start + count; n++) {
        if (widget_type(n) != 4)
            continue;
        if (!(param(n, 0x0C) & (1u << 4)))
            continue;
        int rank = pin_rank(get(n, 0xF1C, 0));
        if (rank > best_rank) {
            path_len = 0;
            if (find_dac(n, 0)) {
                best = n;
                best_rank = rank;
            }
        }
    }
    if (!best)
        return -1;
    pin = best;
    path_len = 0;
    dac = find_dac(pin, 0);
    if (!dac)
        return -1;
    for (int i = 0; i < path_len; i++)
        set(path[i], 0x705, 0);
    uint32_t config = get(pin, 0xF1C, 0);
    int headphone = ((config >> 20) & 0xF) == 2;
    set(pin, 0x707, 0x40u | (headphone ? 0x80u : 0));
    if (param(pin, 0x0C) & (1u << 16))
        set(pin, 0x70C, 2);
    apply_volume();
    set(dac, 0x706, STREAM << 4);
    set4(dac, 0x2, FORMAT);
    static const char *const kinds[] = { "line out", "speaker", "headphones" };
    int kind = (int)((config >> 20) & 0xF);
    strcpy(info.output, kind <= 2 ? kinds[kind] : "output");
    return 0;
}

static int setup_rings(void) {
    corb = PHYS_TO_VIRT(corb_phys = pmm_alloc());
    rirb = PHYS_TO_VIRT(rirb_phys = pmm_alloc());
    if (!corb_phys || !rirb_phys)
        return -1;
    memset(corb, 0, PAGE_SIZE);
    memset((void *)rirb, 0, PAGE_SIZE);
    wr8(regs, CORBCTL, 0);
    wr8(regs, RIRBCTL, 0);
    sleep(1);
    wr8(regs, CORBSIZE, 2);
    wr8(regs, RIRBSIZE, 2);
    wr32(regs, CORBLBASE, (uint32_t)corb_phys);
    wr32(regs, CORBUBASE, (uint32_t)(corb_phys >> 32));
    wr32(regs, RIRBLBASE, (uint32_t)rirb_phys);
    wr32(regs, RIRBUBASE, (uint32_t)(rirb_phys >> 32));
    wr16(regs, CORBRP, 0x8000);
    for (int i = 0; i < 100 && !(rd16(regs, CORBRP) & 0x8000); i++)
        sleep(1);
    wr16(regs, CORBRP, 0);
    for (int i = 0; i < 100 && (rd16(regs, CORBRP) & 0x8000); i++)
        sleep(1);
    wr16(regs, CORBWP, 0);
    wr16(regs, RIRBWP, 0x8000);
    wr16(regs, RINTCNT, 0xFF);
    wr8(regs, RIRBSTS, 0x05);
    rirb_rp = 0;
    wr8(regs, CORBCTL, 2);
    wr8(regs, RIRBCTL, 2);
    sleep(1);
    return 0;
}

static void stream_stop(void) {
    wr32(sd, SD_CTL, rd32(sd, SD_CTL) & ~2u);
    for (int i = 0; i < 100 && (rd32(sd, SD_CTL) & 2); i++)
        sleep(1);
    running = 0;
}

static void stream_start(void) {
    wr32(sd, SD_CTL, 1);
    for (int i = 0; i < 100 && !(rd32(sd, SD_CTL) & 1); i++)
        sleep(1);
    wr32(sd, SD_CTL, 0);
    for (int i = 0; i < 100 && (rd32(sd, SD_CTL) & 1); i++)
        sleep(1);
    memset(ring, 0, RING);
    for (int i = 0; i < PERIODS; i++) {
        bdl[i].addr = ring_phys + (uint64_t)i * PERIOD;
        bdl[i].len = PERIOD;
        bdl[i].ioc = 1;
    }
    wr32(sd, SD_BDPL, (uint32_t)bdl_phys);
    wr32(sd, SD_BDPU, (uint32_t)(bdl_phys >> 32));
    wr32(sd, SD_CBL, RING);
    wr16(sd, SD_LVI, PERIODS - 1);
    wr16(sd, SD_FMT, FORMAT);
    wr8(sd, SD_STS, 0x1C);
    written = played = last_lpib = 0;
    wr32(sd, SD_CTL, (uint32_t)STREAM << 20);
    set(dac, 0x706, STREAM << 4);
    set4(dac, 0x2, FORMAT);
    wr32(sd, SD_CTL, (uint32_t)STREAM << 20 | 2);
    running = 1;
}

static void update_played(void) {
    uint64_t lpib = rd32(sd, SD_LPIB) % RING;
    played += (lpib + RING - last_lpib) % RING;
    last_lpib = lpib;
    if (played > written + RING)
        played = written + RING;
}

static int64_t audio_write(struct file *f, const void *buf, uint64_t n) {
    (void)f;
    const uint8_t *src = buf;
    uint64_t done = 0;
    mutex_lock(&lock);
    if (!running || uptime_ms() - last_activity > 200)
        stream_start();
    while (done < n) {
        update_played();
        if (played > written)
            written = played;
        uint64_t space = RING - PERIOD - (written - played);
        if (written - played >= RING - PERIOD) {
            mutex_unlock(&lock);
            sleep(4);
            mutex_lock(&lock);
            if (!running)
                stream_start();
            continue;
        }
        uint64_t pos = written % RING, chunk = n - done;
        if (chunk > space)
            chunk = space;
        if (chunk > RING - pos)
            chunk = RING - pos;
        memcpy(ring + pos, src + done, chunk);
        written += chunk;
        done += chunk;
        uint64_t tail = written % RING, clear = PERIOD;
        if (clear > RING - tail)
            clear = RING - tail;
        memset(ring + tail, 0, clear);
        info.bytes += chunk;
        last_activity = uptime_ms();
    }
    mutex_unlock(&lock);
    return (int64_t)n;
}

static void audio_close(struct file *f) {
    (void)f;
    mutex_lock(&lock);
    uint64_t end = uptime_ms() + 3000;
    while (running && uptime_ms() < end) {
        update_played();
        if (played >= written)
            break;
        mutex_unlock(&lock);
        sleep(5);
        mutex_lock(&lock);
    }
    if (running)
        stream_stop();
    mutex_unlock(&lock);
}

static const struct file_ops audio_ops = { 0, audio_write, audio_close, 0, 0 };

const struct sound_info *sound(void) {
    return &info;
}

void sound_set_volume(int volume, int muted) {
    if (!info.present)
        return;
    info.volume = volume < 0 ? 0 : volume > 100 ? 100 : volume;
    info.muted = muted;
    mutex_lock(&lock);
    apply_volume();
    mutex_unlock(&lock);
}

int hda_init(void) {
    struct pci_device dev;
    if (!pci_find_class(0x04, 0x03, 0x00, 0, &dev))
        return -1;
    pci_enable(&dev);
    uint32_t bar0 = pci_bar(&dev, 0);
    uint64_t phys = (bar0 & ~0xFULL) | ((bar0 & 0x6) == 0x4 ? (uint64_t)pci_bar(&dev, 1) << 32 : 0);
    regs = phys ? mmio_map(phys, 0x4000) : 0;
    if (!regs)
        return -1;
    wr32(regs, GCTL, rd32(regs, GCTL) & ~1u);
    for (int i = 0; i < 100 && (rd32(regs, GCTL) & 1); i++)
        sleep(1);
    sleep(1);
    wr32(regs, GCTL, rd32(regs, GCTL) | 1);
    for (int i = 0; i < 100 && !(rd32(regs, GCTL) & 1); i++)
        sleep(1);
    if (!(rd32(regs, GCTL) & 1))
        return -1;
    sleep(10);
    wr32(regs, INTCTL, 0);
    uint16_t codecs = rd16(regs, STATESTS);
    if (!codecs) {
        kprintf("[--] Sound: HD Audio controller without a codec\n");
        return -1;
    }
    for (codec = 0; codec < 15 && !(codecs & (1u << codec)); codec++)
        ;
    if (setup_rings())
        return -1;
    uint32_t vendor = param(0, 0x00);
    info.volume = 80;
    if (setup_codec()) {
        kprintf("[--] Sound: codec %08x has no usable output\n", vendor);
        return -1;
    }
    int iss = (rd16(regs, GCAP) >> 8) & 0xF;
    sd = regs + 0x80 + iss * 0x20;
    ring_phys = pmm_alloc_contig(RING / PAGE_SIZE);
    bdl_phys = pmm_alloc();
    if (!ring_phys || !bdl_phys)
        return -1;
    ring = PHYS_TO_VIRT(ring_phys);
    bdl = PHYS_TO_VIRT(bdl_phys);
    memset(bdl, 0, PAGE_SIZE);
    info.present = 1;
    info.rate = 48000;
    info.channels = 2;
    info.bits = 16;
    ksnprintf(info.codec, sizeof info.codec, "HD Audio codec %04x:%04x", vendor >> 16, vendor & 0xFFFF);
    devfs_add("audio", 0666, &audio_ops);
    kprintf("[OK] Sound: %s, %s on node %d, 48 kHz 16-bit stereo at /dev/audio\n", info.codec, info.output, pin);
    return 0;
}
