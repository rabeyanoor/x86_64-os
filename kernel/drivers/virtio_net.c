#include <net/net.h>
#include <drivers/pci.h>
#include <drivers/virtio.h>
#include <arch/io.h>
#include <mm/pmm.h>
#include <sync/sync.h>
#include <lib/string.h>
#include <kernel/printk.h>

#define FEATURE_MAC  (1u << 5)
#define NET_HDR_SIZE 10
#define BUF_SIZE     2048
#define RX_BUFFERS   64
#define TX_BUFFERS   32

static struct virtq rxq, txq;
static uint16_t iobase;
static uint64_t rx_phys, tx_phys;
static uint16_t tx_next, tx_in_flight;
static mutex_t tx_lock;
static int ready;
static struct virtio_irq irq;

static void net_irq(struct regs *r) {
    (void)r;
    virtio_irq_handle(&irq);
}

static void rx_post(uint16_t i) {
    rxq.desc[i] = (struct virtq_desc){ rx_phys + (uint64_t)i * BUF_SIZE, BUF_SIZE, VIRTQ_WRITE, 0 };
    uint16_t idx = rxq.avail[1];
    rxq.avail[2 + idx % rxq.size] = i;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    rxq.avail[1] = idx + 1;
}

int virtio_net_init(void) {
    struct pci_device d;
    if (!pci_find(0x1AF4, 0x1000, &d))
        return -1;
    uint32_t bar = pci_bar(&d, 0);
    if (!(bar & 1))
        return -1;
    pci_enable(&d);
    iobase = bar & 0xFFFC;
    uint32_t features = virtio_start(iobase, FEATURE_MAC);
    if (virtq_init(&rxq, iobase, 0) || virtq_init(&txq, iobase, 1))
        return -1;
    if (rxq.size < RX_BUFFERS || txq.size < TX_BUFFERS)
        return -1;
    virtio_irq_attach(&irq, &d, iobase, net_irq);
    rx_phys = pmm_alloc_contig(RX_BUFFERS * BUF_SIZE / PAGE_SIZE);
    tx_phys = pmm_alloc_contig(TX_BUFFERS * BUF_SIZE / PAGE_SIZE);
    if (!rx_phys || !tx_phys)
        return -1;
    for (uint16_t i = 0; i < RX_BUFFERS; i++)
        rx_post(i);
    if (features & FEATURE_MAC) {
        for (int i = 0; i < ETH_ALEN; i++)
            net_cfg.mac[i] = inb(iobase + VIRTIO_CONFIG + i);
    } else {
        static const uint8_t fallback[ETH_ALEN] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
        memcpy(net_cfg.mac, fallback, ETH_ALEN);
    }
    virtio_ready(iobase);
    outw(iobase + VIRTIO_QUEUE_NOTIFY, 0);
    ready = 1;
    kprintf("[OK] Network: virtio-net, MAC %02x:%02x:%02x:%02x:%02x:%02x",
            net_cfg.mac[0], net_cfg.mac[1], net_cfg.mac[2], net_cfg.mac[3], net_cfg.mac[4], net_cfg.mac[5]);
    if (irq.line >= 0)
        kprintf(", IRQ %d\n", irq.line);
    else
        kprintf(", polling\n");
    return 0;
}

static void tx_reclaim(void) {
    while (virtq_poll(&txq, 0, 0))
        tx_in_flight--;
}

int virtio_net_send(const void *frame, uint64_t len) {
    if (!ready || len > BUF_SIZE - NET_HDR_SIZE)
        return -EINVAL;
    mutex_lock(&tx_lock);
    tx_reclaim();
    while (tx_in_flight >= TX_BUFFERS) {
        asm volatile ("pause");
        tx_reclaim();
    }
    uint16_t i = tx_next;
    tx_next = (tx_next + 1) % TX_BUFFERS;
    uint8_t *buf = PHYS_TO_VIRT(tx_phys + (uint64_t)i * BUF_SIZE);
    memset(buf, 0, NET_HDR_SIZE);
    memcpy(buf + NET_HDR_SIZE, frame, len);
    txq.desc[i] = (struct virtq_desc){ tx_phys + (uint64_t)i * BUF_SIZE, NET_HDR_SIZE + len, 0, 0 };
    tx_in_flight++;
    virtq_submit(&txq, i);
    net_cfg.tx_packets++;
    net_cfg.tx_bytes += len;
    mutex_unlock(&tx_lock);
    return 0;
}

int virtio_net_wait(void) {
    if (!virtio_irq_active(&irq))
        return 0;
    if (!virtq_pending(&rxq))
        sem_wait(&irq.event);
    while (sem_trywait(&irq.event))
        ;
    return 1;
}

uint64_t virtio_net_interrupts(void) {
    return irq.count;
}

int virtio_net_poll(void *frame, uint64_t max) {
    if (!ready)
        return 0;
    uint32_t id, len;
    if (!virtq_poll(&rxq, &id, &len))
        return 0;
    int n = 0;
    if (id < RX_BUFFERS && len > NET_HDR_SIZE) {
        n = len - NET_HDR_SIZE;
        if ((uint64_t)n > max)
            n = max;
        memcpy(frame, (uint8_t *)PHYS_TO_VIRT(rx_phys + (uint64_t)id * BUF_SIZE) + NET_HDR_SIZE, n);
        net_cfg.rx_packets++;
        net_cfg.rx_bytes += n;
    }
    if (id < RX_BUFFERS)
        rx_post((uint16_t)id);
    outw(iobase + VIRTIO_QUEUE_NOTIFY, 0);
    return n ? n : -1;
}
