#include <drivers/virtio_blk.h>
#include <drivers/pci.h>
#include <drivers/virtio.h>
#include <arch/io.h>
#include <mm/pmm.h>
#include <sync/sync.h>
#include <lib/string.h>
#include <kernel/printk.h>

#define REQ_IN  0
#define REQ_OUT 1
#define BUF_PAGES 8
#define MAX_SECTORS (BUF_PAGES * PAGE_SIZE / SECTOR_SIZE)

struct request {
    uint32_t type;
    uint32_t reserved;
    uint64_t sector;
} __attribute__((packed));

static struct virtq queue;
static uint16_t iobase;
static uint64_t capacity;
static int present;
static mutex_t lock;
static uint64_t req_phys, buf_phys;
static struct virtio_irq irq;
static int irq_announced;
static struct disk disk;

static int disk_read(struct disk *d, uint64_t lba, uint32_t count, void *buf);
static int disk_write(struct disk *d, uint64_t lba, uint32_t count, const void *buf);

static void blk_irq(struct regs *r) {
    (void)r;
    virtio_irq_handle(&irq);
}

int virtio_blk_probe(void) {
    struct pci_device d;
    if (!pci_find(0x1AF4, 0x1001, &d))
        return -1;
    uint32_t bar = pci_bar(&d, 0);
    if (!(bar & 1)) {
        kprintf("[WARN] virtio-blk has no I/O BAR (legacy mode off)\n");
        return -1;
    }
    pci_enable(&d);
    iobase = bar & 0xFFFC;
    virtio_start(iobase, 0);
    if (virtq_init(&queue, iobase, 0)) {
        outb(iobase + VIRTIO_STATUS, VIRTIO_FAILED);
        return -1;
    }
    virtio_irq_attach(&irq, &d, iobase, blk_irq);
    req_phys = pmm_alloc();
    buf_phys = pmm_alloc_contig(BUF_PAGES);
    if (!req_phys || !buf_phys)
        return -1;
    virtio_ready(iobase);
    capacity = inl(iobase + VIRTIO_CONFIG) | ((uint64_t)inl(iobase + VIRTIO_CONFIG + 4) << 32);
    present = 1;
    strcpy(disk.name, "vda");
    strcpy(disk.model, "VirtIO Disk");
    disk.bus = irq.line >= 0 ? "virtio" : "virtio (polling)";
    disk.sectors = capacity;
    disk.read = disk_read;
    disk.write = disk_write;
    return blk_register(&disk);
}

static int transfer(uint32_t type, uint64_t lba, uint32_t count) {
    struct request *req = PHYS_TO_VIRT(req_phys);
    volatile uint8_t *status = (uint8_t *)req + sizeof *req;
    req->type = type;
    req->reserved = 0;
    req->sector = lba;
    *status = 0xFF;

    queue.desc[0] = (struct virtq_desc){ req_phys, sizeof *req, VIRTQ_NEXT, 1 };
    queue.desc[1] = (struct virtq_desc){ buf_phys, count * SECTOR_SIZE,
                                         VIRTQ_NEXT | (type == REQ_IN ? VIRTQ_WRITE : 0), 2 };
    queue.desc[2] = (struct virtq_desc){ req_phys + sizeof *req, 1, VIRTQ_WRITE, 0 };
    virtq_submit(&queue, 0);
    if (virtio_irq_active(&irq)) {
        if (!irq_announced) {
            irq_announced = 1;
            kprintf("[OK] Disk: virtio-blk now waits for interrupts\n");
        }
        while (!virtq_pending(&queue))
            sem_wait(&irq.event);
        while (sem_trywait(&irq.event))
            ;
        virtq_poll(&queue, 0, 0);
    } else {
        while (!virtq_poll(&queue, 0, 0))
            asm volatile ("pause");
        if (irq.line < 0)
            inb(iobase + VIRTIO_ISR);
    }
    return *status == 0 ? 0 : -1;
}

static int rw(uint32_t type, uint64_t lba, uint32_t count, uint8_t *buf) {
    if (!present || lba + count > capacity)
        return -1;
    mutex_lock(&lock);
    int r = 0;
    while (count && r == 0) {
        uint32_t n = count > MAX_SECTORS ? MAX_SECTORS : count;
        if (type == REQ_OUT)
            memcpy(PHYS_TO_VIRT(buf_phys), buf, n * SECTOR_SIZE);
        r = transfer(type, lba, n);
        if (type == REQ_IN && r == 0)
            memcpy(buf, PHYS_TO_VIRT(buf_phys), n * SECTOR_SIZE);
        lba += n;
        buf += n * SECTOR_SIZE;
        count -= n;
    }
    mutex_unlock(&lock);
    return r;
}

static int disk_read(struct disk *d, uint64_t lba, uint32_t count, void *buf) {
    (void)d;
    return rw(REQ_IN, lba, count, buf);
}

static int disk_write(struct disk *d, uint64_t lba, uint32_t count, const void *buf) {
    (void)d;
    return rw(REQ_OUT, lba, count, (uint8_t *)buf);
}
