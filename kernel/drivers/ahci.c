#include <drivers/virtio_blk.h>
#include <drivers/pci.h>
#include <drivers/timer.h>
#include <mm/mmio.h>
#include <mm/pmm.h>
#include <sync/sync.h>
#include <kernel/printk.h>
#include <lib/printf.h>
#include <lib/string.h>

#define HBA_CAP   0x00
#define HBA_GHC   0x04
#define HBA_PI    0x0C
#define GHC_AE    (1u << 31)

#define PORT_CLB  0x00
#define PORT_CLBU 0x04
#define PORT_FB   0x08
#define PORT_FBU  0x0C
#define PORT_IS   0x10
#define PORT_IE   0x14
#define PORT_CMD  0x18
#define PORT_TFD  0x20
#define PORT_SIG  0x24
#define PORT_SSTS 0x28
#define PORT_SERR 0x30
#define PORT_CI   0x38

#define CMD_ST  (1u << 0)
#define CMD_FRE (1u << 4)
#define CMD_FR  (1u << 14)
#define CMD_CR  (1u << 15)

#define SIG_ATA      0x00000101
#define BOUNCE_PAGES 8
#define MAX_SECTORS  (BOUNCE_PAGES * PAGE_SIZE / SECTOR_SIZE)
#define MAX_PORTS    4

struct ahci_port {
    volatile uint8_t *regs;
    uint64_t list_phys, table_phys, buf_phys;
    mutex_t lock;
    struct disk disk;
};

static volatile uint8_t *abar;
static struct ahci_port ports[MAX_PORTS];
static int port_count;

static uint32_t rd(volatile uint8_t *base, uint32_t off) {
    return *(volatile uint32_t *)(base + off);
}

static void wr(volatile uint8_t *base, uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(base + off) = v;
}

static int wait_clear(volatile uint8_t *base, uint32_t off, uint32_t bits, int ms) {
    uint64_t end = uptime_ms() + (uint64_t)ms;
    while (rd(base, off) & bits)
        if (uptime_ms() > end)
            return -1;
    return 0;
}

static int stop(volatile uint8_t *p) {
    wr(p, PORT_CMD, rd(p, PORT_CMD) & ~(CMD_ST | CMD_FRE));
    return wait_clear(p, PORT_CMD, CMD_CR | CMD_FR, 500);
}

static void start(volatile uint8_t *p) {
    wait_clear(p, PORT_CMD, CMD_CR, 500);
    wr(p, PORT_CMD, rd(p, PORT_CMD) | CMD_FRE);
    wr(p, PORT_CMD, rd(p, PORT_CMD) | CMD_ST);
}

static int command(struct ahci_port *ap, uint8_t op, uint64_t lba, uint32_t count, int write, uint32_t bytes) {
    volatile uint8_t *p = ap->regs;
    if (wait_clear(p, PORT_TFD, 0x88, 1000))
        return -1;
    uint32_t *header = PHYS_TO_VIRT(ap->list_phys);
    memset(header, 0, 32);
    header[0] = 5 | (write ? 1u << 6 : 0) | (1u << 16);
    header[2] = (uint32_t)ap->table_phys;
    header[3] = (uint32_t)(ap->table_phys >> 32);
    uint8_t *table = PHYS_TO_VIRT(ap->table_phys);
    memset(table, 0, 0x80 + 16);
    uint8_t *fis = table;
    fis[0] = 0x27;
    fis[1] = 0x80;
    fis[2] = op;
    fis[4] = (uint8_t)lba;
    fis[5] = (uint8_t)(lba >> 8);
    fis[6] = (uint8_t)(lba >> 16);
    fis[7] = 0x40;
    fis[8] = (uint8_t)(lba >> 24);
    fis[9] = (uint8_t)(lba >> 32);
    fis[10] = (uint8_t)(lba >> 40);
    fis[12] = (uint8_t)count;
    fis[13] = (uint8_t)(count >> 8);
    uint32_t *prd = (uint32_t *)(table + 0x80);
    prd[0] = (uint32_t)ap->buf_phys;
    prd[1] = (uint32_t)(ap->buf_phys >> 32);
    prd[3] = bytes - 1;
    wr(p, PORT_IS, 0xFFFFFFFF);
    wr(p, PORT_CI, 1);
    uint64_t end = uptime_ms() + 5000;
    while (rd(p, PORT_CI) & 1) {
        if (rd(p, PORT_IS) & (1u << 30))
            return -1;
        if (uptime_ms() > end)
            return -1;
    }
    return rd(p, PORT_TFD) & 1 ? -1 : 0;
}

static int transfer(struct disk *d, uint64_t lba, uint32_t count, uint8_t *buf, int write) {
    struct ahci_port *ap = d->ctx;
    mutex_lock(&ap->lock);
    int r = 0;
    while (count && !r) {
        uint32_t n = count > MAX_SECTORS ? MAX_SECTORS : count;
        if (write)
            memcpy(PHYS_TO_VIRT(ap->buf_phys), buf, n * SECTOR_SIZE);
        r = command(ap, write ? 0x35 : 0x25, lba, n, write, n * SECTOR_SIZE);
        if (!write && !r)
            memcpy(buf, PHYS_TO_VIRT(ap->buf_phys), n * SECTOR_SIZE);
        lba += n;
        buf += n * SECTOR_SIZE;
        count -= n;
    }
    mutex_unlock(&ap->lock);
    return r;
}

static int ahci_read(struct disk *d, uint64_t lba, uint32_t count, void *buf) {
    return transfer(d, lba, count, buf, 0);
}

static int ahci_write(struct disk *d, uint64_t lba, uint32_t count, const void *buf) {
    return transfer(d, lba, count, (uint8_t *)buf, 1);
}

static void ata_string(const uint16_t *words, int n, char *out) {
    for (int i = 0; i < n; i++) {
        out[i * 2] = (char)(words[i] >> 8);
        out[i * 2 + 1] = (char)words[i];
    }
    int len = n * 2;
    out[len] = 0;
    while (len > 0 && out[len - 1] == ' ')
        out[--len] = 0;
}

static int setup_port(int index) {
    struct ahci_port *ap = &ports[port_count];
    volatile uint8_t *p = abar + 0x100 + index * 0x80;
    ap->regs = p;
    if (stop(p))
        return -1;
    ap->list_phys = pmm_alloc();
    ap->table_phys = pmm_alloc();
    ap->buf_phys = pmm_alloc_contig(BOUNCE_PAGES);
    if (!ap->list_phys || !ap->table_phys || !ap->buf_phys)
        return -1;
    memset(PHYS_TO_VIRT(ap->list_phys), 0, PAGE_SIZE);
    memset(PHYS_TO_VIRT(ap->table_phys), 0, PAGE_SIZE);
    uint64_t fis = ap->list_phys + 1024;
    wr(p, PORT_CLB, (uint32_t)ap->list_phys);
    wr(p, PORT_CLBU, (uint32_t)(ap->list_phys >> 32));
    wr(p, PORT_FB, (uint32_t)fis);
    wr(p, PORT_FBU, (uint32_t)(fis >> 32));
    wr(p, PORT_SERR, 0xFFFFFFFF);
    wr(p, PORT_IS, 0xFFFFFFFF);
    wr(p, PORT_IE, 0);
    start(p);
    if (command(ap, 0xEC, 0, 0, 0, 512))
        return -1;
    const uint16_t *id = PHYS_TO_VIRT(ap->buf_phys);
    uint64_t sectors = (uint64_t)id[100] | (uint64_t)id[101] << 16 | (uint64_t)id[102] << 32 | (uint64_t)id[103] << 48;
    if (!sectors)
        sectors = (uint64_t)id[60] | (uint64_t)id[61] << 16;
    if (!sectors)
        return -1;
    struct disk *d = &ap->disk;
    ksnprintf(d->name, sizeof d->name, "sd%c", 'a' + port_count);
    ata_string(id + 27, 20, d->model);
    d->bus = "SATA (AHCI)";
    d->sectors = sectors;
    d->read = ahci_read;
    d->write = ahci_write;
    d->ctx = ap;
    port_count++;
    return blk_register(d);
}

int ahci_probe(void) {
    struct pci_device dev;
    if (!pci_find_class(0x01, 0x06, 0x01, 0, &dev))
        return -1;
    pci_enable(&dev);
    uint64_t phys = pci_bar(&dev, 5) & ~0xFULL;
    abar = phys ? mmio_map(phys, 0x1100) : 0;
    if (!abar)
        return -1;
    wr(abar, HBA_GHC, rd(abar, HBA_GHC) | GHC_AE);
    uint32_t implemented = rd(abar, HBA_PI);
    int found = 0;
    for (int i = 0; i < 32 && port_count < MAX_PORTS; i++) {
        if (!(implemented & (1u << i)))
            continue;
        volatile uint8_t *p = abar + 0x100 + i * 0x80;
        uint32_t ssts = rd(p, PORT_SSTS);
        if ((ssts & 0xF) != 3 || ((ssts >> 8) & 0xF) != 1 || rd(p, PORT_SIG) != SIG_ATA)
            continue;
        if (setup_port(i) == 0)
            found++;
    }
    kprintf("[OK] AHCI: %d SATA disk%s\n", found, found == 1 ? "" : "s");
    return found ? 0 : -1;
}
