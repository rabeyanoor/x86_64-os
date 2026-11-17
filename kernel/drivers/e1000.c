#include <net/net.h>
#include <drivers/pci.h>
#include <drivers/timer.h>
#include <mm/mmio.h>
#include <mm/pmm.h>
#include <sync/sync.h>
#include <kernel/printk.h>
#include <lib/string.h>

#define REG_CTRL  0x0000
#define REG_EERD  0x0014
#define REG_IMC   0x00D8
#define REG_RCTL  0x0100
#define REG_TCTL  0x0400
#define REG_TIPG  0x0410
#define REG_RDBAL 0x2800
#define REG_RDBAH 0x2804
#define REG_RDLEN 0x2808
#define REG_RDH   0x2810
#define REG_RDT   0x2818
#define REG_TDBAL 0x3800
#define REG_TDBAH 0x3804
#define REG_TDLEN 0x3808
#define REG_TDH   0x3810
#define REG_TDT   0x3818
#define REG_MTA   0x5200
#define REG_RAL   0x5400
#define REG_RAH   0x5404

#define CTRL_SLU  (1u << 6)
#define CTRL_ASDE (1u << 5)
#define CTRL_RST  (1u << 26)

#define RX_COUNT 32
#define TX_COUNT 16
#define BUF_SIZE 2048

struct rx_desc {
    uint64_t addr;
    uint16_t length, checksum;
    uint8_t status, errors;
    uint16_t special;
} __attribute__((packed));

struct tx_desc {
    uint64_t addr;
    uint16_t length;
    uint8_t cso, cmd, status, css;
    uint16_t special;
} __attribute__((packed));

static const uint16_t supported[] = { 0x100E, 0x100F, 0x1004, 0x10D3, 0x10EA, 0x10EF, 0x1502 };

static volatile uint8_t *regs;
static volatile struct rx_desc *rx;
static volatile struct tx_desc *tx;
static uint64_t rx_buf, tx_buf;
static uint32_t rx_cur, tx_cur;
static mutex_t tx_lock;
static int eeprom_shift;

static uint32_t rd(uint32_t off) {
    return *(volatile uint32_t *)(regs + off);
}

static void wr(uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(regs + off) = v;
}

static int eeprom_read(uint8_t addr, uint16_t *out) {
    wr(REG_EERD, 1u | (uint32_t)addr << eeprom_shift);
    for (int i = 0; i < 100000; i++) {
        uint32_t v = rd(REG_EERD);
        if (v & (eeprom_shift == 8 ? 0x10u : 0x02u)) {
            *out = (uint16_t)(v >> 16);
            return 0;
        }
    }
    return -1;
}

static void read_mac(void) {
    uint32_t lo = rd(REG_RAL), hi = rd(REG_RAH);
    if (hi & (1u << 31)) {
        for (int i = 0; i < 4; i++)
            net_cfg.mac[i] = (uint8_t)(lo >> (8 * i));
        net_cfg.mac[4] = (uint8_t)hi;
        net_cfg.mac[5] = (uint8_t)(hi >> 8);
        return;
    }
    for (int i = 0; i < 3; i++) {
        uint16_t w = 0;
        eeprom_read((uint8_t)i, &w);
        net_cfg.mac[i * 2] = (uint8_t)w;
        net_cfg.mac[i * 2 + 1] = (uint8_t)(w >> 8);
    }
    wr(REG_RAL, net_cfg.mac[0] | net_cfg.mac[1] << 8 | net_cfg.mac[2] << 16 | (uint32_t)net_cfg.mac[3] << 24);
    wr(REG_RAH, net_cfg.mac[4] | net_cfg.mac[5] << 8 | 1u << 31);
}

static int e1000_send(const void *frame, uint64_t len) {
    if (len > BUF_SIZE)
        return -EINVAL;
    mutex_lock(&tx_lock);
    volatile struct tx_desc *d = &tx[tx_cur];
    uint64_t end = uptime_ms() + 100;
    while (d->cmd && !(d->status & 1)) {
        if (uptime_ms() > end) {
            mutex_unlock(&tx_lock);
            return -EIO;
        }
    }
    memcpy(PHYS_TO_VIRT(tx_buf + (uint64_t)tx_cur * BUF_SIZE), frame, len);
    d->addr = tx_buf + (uint64_t)tx_cur * BUF_SIZE;
    d->length = (uint16_t)len;
    d->status = 0;
    d->cmd = 0x0B;
    tx_cur = (tx_cur + 1) % TX_COUNT;
    wr(REG_TDT, tx_cur);
    net_cfg.tx_packets++;
    net_cfg.tx_bytes += len;
    mutex_unlock(&tx_lock);
    return 0;
}

static int e1000_poll(void *frame, uint64_t max) {
    volatile struct rx_desc *d = &rx[rx_cur];
    if (!(d->status & 1))
        return 0;
    int n = 0;
    if ((d->status & 2) && !d->errors) {
        n = d->length > max ? (int)max : d->length;
        memcpy(frame, PHYS_TO_VIRT(rx_buf + (uint64_t)rx_cur * BUF_SIZE), n);
        net_cfg.rx_packets++;
        net_cfg.rx_bytes += n;
    }
    d->status = 0;
    wr(REG_RDT, rx_cur);
    rx_cur = (rx_cur + 1) % RX_COUNT;
    return n ? n : -1;
}

static int e1000_wait(void) {
    return 0;
}

static const struct nic e1000_nic = { "e1000", e1000_send, e1000_poll, e1000_wait };

static int find(struct pci_device *dev) {
    for (unsigned i = 0; i < sizeof supported / sizeof *supported; i++)
        if (pci_find(0x8086, supported[i], dev))
            return 1;
    return 0;
}

int e1000_init(void) {
    struct pci_device dev;
    if (!find(&dev))
        return -1;
    pci_enable(&dev);
    uint32_t bar0 = pci_bar(&dev, 0);
    uint64_t phys = (bar0 & ~0xFULL) | ((bar0 & 0x6) == 0x4 ? (uint64_t)pci_bar(&dev, 1) << 32 : 0);
    regs = phys && !(bar0 & 1) ? mmio_map(phys, 0x20000) : 0;
    if (!regs)
        return -1;
    eeprom_shift = dev.device == 0x100E || dev.device == 0x100F || dev.device == 0x1004 ? 8 : 2;
    wr(REG_IMC, 0xFFFFFFFF);
    wr(REG_CTRL, rd(REG_CTRL) | CTRL_RST);
    uint64_t end = uptime_ms() + 100;
    while ((rd(REG_CTRL) & CTRL_RST) && uptime_ms() < end)
        ;
    wr(REG_IMC, 0xFFFFFFFF);
    wr(REG_CTRL, (rd(REG_CTRL) | CTRL_SLU | CTRL_ASDE) & ~(1u << 3));
    read_mac();
    for (int i = 0; i < 128; i++)
        wr(REG_MTA + i * 4, 0);
    uint64_t rx_ring = pmm_alloc(), tx_ring = pmm_alloc();
    rx_buf = pmm_alloc_contig(RX_COUNT * BUF_SIZE / PAGE_SIZE);
    tx_buf = pmm_alloc_contig(TX_COUNT * BUF_SIZE / PAGE_SIZE);
    if (!rx_ring || !tx_ring || !rx_buf || !tx_buf)
        return -1;
    rx = PHYS_TO_VIRT(rx_ring);
    tx = PHYS_TO_VIRT(tx_ring);
    memset((void *)rx, 0, PAGE_SIZE);
    memset((void *)tx, 0, PAGE_SIZE);
    for (int i = 0; i < RX_COUNT; i++)
        rx[i].addr = rx_buf + (uint64_t)i * BUF_SIZE;
    wr(REG_RDBAL, (uint32_t)rx_ring);
    wr(REG_RDBAH, (uint32_t)(rx_ring >> 32));
    wr(REG_RDLEN, RX_COUNT * sizeof(struct rx_desc));
    wr(REG_RDH, 0);
    wr(REG_RDT, RX_COUNT - 1);
    wr(REG_RCTL, (1u << 1) | (1u << 15) | (1u << 26));
    wr(REG_TDBAL, (uint32_t)tx_ring);
    wr(REG_TDBAH, (uint32_t)(tx_ring >> 32));
    wr(REG_TDLEN, TX_COUNT * sizeof(struct tx_desc));
    wr(REG_TDH, 0);
    wr(REG_TDT, 0);
    wr(REG_TCTL, (1u << 1) | (1u << 3) | (0x10u << 4) | (0x40u << 12));
    wr(REG_TIPG, 0x0060200A);
    net_nic = &e1000_nic;
    kprintf("[OK] Network: Intel e1000 (%04x), MAC %02x:%02x:%02x:%02x:%02x:%02x\n", dev.device, net_cfg.mac[0],
            net_cfg.mac[1], net_cfg.mac[2], net_cfg.mac[3], net_cfg.mac[4], net_cfg.mac[5]);
    return 0;
}
