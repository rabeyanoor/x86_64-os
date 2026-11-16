#include <drivers/virtio_blk.h>
#include <drivers/pci.h>
#include <drivers/timer.h>
#include <mm/mmio.h>
#include <mm/pmm.h>
#include <sync/sync.h>
#include <kernel/printk.h>
#include <lib/string.h>

#define REG_CAP  0x00
#define REG_CC   0x14
#define REG_CSTS 0x1C
#define REG_AQA  0x24
#define REG_ASQ  0x28
#define REG_ACQ  0x30

#define QUEUE_SIZE  16
#define MAX_SECTORS 16

struct sqe {
    uint32_t cdw0, nsid, cdw2, cdw3;
    uint64_t mptr, prp1, prp2;
    uint32_t cdw10, cdw11, cdw12, cdw13, cdw14, cdw15;
};

struct cqe {
    uint32_t dw0, dw1;
    uint16_t sq_head, sq_id;
    uint16_t cid, status;
};

struct queue {
    uint64_t sq_phys, cq_phys;
    struct sqe *sq;
    volatile struct cqe *cq;
    uint16_t tail, head, phase, qid;
};

static volatile uint8_t *regs;
static uint32_t stride;
static struct queue admin, io;
static uint64_t buf_phys;
static uint16_t next_cid;
static mutex_t lock;
static struct disk disk;

static uint32_t rd32(uint32_t off) {
    return *(volatile uint32_t *)(regs + off);
}

static uint64_t rd64(uint32_t off) {
    return rd32(off) | (uint64_t)rd32(off + 4) << 32;
}

static void wr32(uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(regs + off) = v;
}

static void wr64(uint32_t off, uint64_t v) {
    wr32(off, (uint32_t)v);
    wr32(off + 4, (uint32_t)(v >> 32));
}

static int queue_init(struct queue *q, uint16_t qid) {
    q->sq_phys = pmm_alloc();
    q->cq_phys = pmm_alloc();
    if (!q->sq_phys || !q->cq_phys)
        return -1;
    q->sq = PHYS_TO_VIRT(q->sq_phys);
    q->cq = PHYS_TO_VIRT(q->cq_phys);
    memset(q->sq, 0, PAGE_SIZE);
    memset((void *)q->cq, 0, PAGE_SIZE);
    q->tail = q->head = 0;
    q->phase = 1;
    q->qid = qid;
    return 0;
}

static int submit(struct queue *q, struct sqe *cmd) {
    cmd->cdw0 = (cmd->cdw0 & 0xFFFF) | (uint32_t)next_cid++ << 16;
    q->sq[q->tail] = *cmd;
    q->tail = (q->tail + 1) % QUEUE_SIZE;
    wr32(0x1000 + (2 * q->qid) * stride, q->tail);
    uint64_t end = uptime_ms() + 5000;
    for (;;) {
        volatile struct cqe *e = &q->cq[q->head];
        if ((e->status & 1) == q->phase) {
            int status = e->status >> 1;
            q->head = (q->head + 1) % QUEUE_SIZE;
            if (q->head == 0)
                q->phase ^= 1;
            wr32(0x1000 + (2 * q->qid + 1) * stride, q->head);
            return status ? -1 : 0;
        }
        if (uptime_ms() > end)
            return -1;
    }
}

static int rw(uint8_t op, uint64_t lba, uint32_t count) {
    struct sqe c;
    memset(&c, 0, sizeof c);
    c.cdw0 = op;
    c.nsid = 1;
    c.prp1 = buf_phys;
    c.prp2 = count * SECTOR_SIZE > PAGE_SIZE ? buf_phys + PAGE_SIZE : 0;
    c.cdw10 = (uint32_t)lba;
    c.cdw11 = (uint32_t)(lba >> 32);
    c.cdw12 = count - 1;
    return submit(&io, &c);
}

static int transfer(uint64_t lba, uint32_t count, uint8_t *buf, int write) {
    mutex_lock(&lock);
    int r = 0;
    while (count && !r) {
        uint32_t n = count > MAX_SECTORS ? MAX_SECTORS : count;
        if (write)
            memcpy(PHYS_TO_VIRT(buf_phys), buf, n * SECTOR_SIZE);
        r = rw(write ? 0x01 : 0x02, lba, n);
        if (!write && !r)
            memcpy(buf, PHYS_TO_VIRT(buf_phys), n * SECTOR_SIZE);
        lba += n;
        buf += n * SECTOR_SIZE;
        count -= n;
    }
    mutex_unlock(&lock);
    return r;
}

static int nvme_read(struct disk *d, uint64_t lba, uint32_t count, void *buf) {
    (void)d;
    return transfer(lba, count, buf, 0);
}

static int nvme_write(struct disk *d, uint64_t lba, uint32_t count, const void *buf) {
    (void)d;
    return transfer(lba, count, (uint8_t *)buf, 1);
}

static int wait_ready(int ready) {
    uint64_t end = uptime_ms() + 2000;
    while ((rd32(REG_CSTS) & 1) != (uint32_t)ready)
        if (uptime_ms() > end)
            return -1;
    return 0;
}

static int identify(uint32_t cns, uint32_t nsid) {
    struct sqe c;
    memset(&c, 0, sizeof c);
    c.cdw0 = 0x06;
    c.nsid = nsid;
    c.prp1 = buf_phys;
    c.cdw10 = cns;
    return submit(&admin, &c);
}

static int create_queues(void) {
    struct sqe c;
    memset(&c, 0, sizeof c);
    c.cdw0 = 0x05;
    c.prp1 = io.cq_phys;
    c.cdw10 = (uint32_t)(QUEUE_SIZE - 1) << 16 | 1;
    c.cdw11 = 1;
    if (submit(&admin, &c))
        return -1;
    memset(&c, 0, sizeof c);
    c.cdw0 = 0x01;
    c.prp1 = io.sq_phys;
    c.cdw10 = (uint32_t)(QUEUE_SIZE - 1) << 16 | 1;
    c.cdw11 = 1u << 16 | 1;
    return submit(&admin, &c);
}

int nvme_probe(void) {
    struct pci_device dev;
    if (!pci_find_class(0x01, 0x08, 0x02, 0, &dev))
        return -1;
    pci_enable(&dev);
    uint32_t bar0 = pci_bar(&dev, 0);
    uint64_t phys = (bar0 & ~0xFULL) | ((bar0 & 0x6) == 0x4 ? (uint64_t)pci_bar(&dev, 1) << 32 : 0);
    regs = phys ? mmio_map(phys, 0x2000) : 0;
    if (!regs)
        return -1;
    uint64_t cap = rd64(REG_CAP);
    stride = 4u << ((cap >> 32) & 0xF);
    if (((cap >> 48) & 0xF) > 0) {
        kprintf("[WARN] NVMe: controller needs pages larger than 4 KB\n");
        return -1;
    }
    wr32(REG_CC, rd32(REG_CC) & ~1u);
    if (wait_ready(0) || queue_init(&admin, 0) || queue_init(&io, 1))
        return -1;
    buf_phys = pmm_alloc_contig(2);
    if (!buf_phys)
        return -1;
    wr32(REG_AQA, (QUEUE_SIZE - 1) << 16 | (QUEUE_SIZE - 1));
    wr64(REG_ASQ, admin.sq_phys);
    wr64(REG_ACQ, admin.cq_phys);
    wr32(REG_CC, 1 | 6u << 16 | 4u << 20);
    if (wait_ready(1) || identify(1, 0))
        return -1;
    const char *id = PHYS_TO_VIRT(buf_phys);
    int len = 40;
    memcpy(disk.model, id + 24, 40);
    while (len > 0 && (disk.model[len - 1] == ' ' || disk.model[len - 1] == 0))
        len--;
    disk.model[len] = 0;
    if (identify(0, 1))
        return -1;
    const uint8_t *ns = PHYS_TO_VIRT(buf_phys);
    uint64_t sectors = 0;
    memcpy(&sectors, ns, 8);
    uint32_t lbaf;
    memcpy(&lbaf, ns + 128 + 4 * (ns[26] & 0xF), 4);
    uint32_t shift = (lbaf >> 16) & 0xFF;
    if (shift != 9) {
        kprintf("[WARN] NVMe: %u-byte sectors are not supported\n", 1u << shift);
        return -1;
    }
    if (!sectors || create_queues())
        return -1;
    strcpy(disk.name, "nvme0");
    disk.bus = "NVMe";
    disk.sectors = sectors;
    disk.read = nvme_read;
    disk.write = nvme_write;
    return blk_register(&disk);
}
