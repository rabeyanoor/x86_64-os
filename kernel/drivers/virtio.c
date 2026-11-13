#include <drivers/virtio.h>
#include <arch/io.h>
#include <mm/pmm.h>
#include <arch/pic.h>

uint32_t virtio_start(uint16_t iobase, uint32_t features) {
    outb(iobase + VIRTIO_STATUS, 0);
    outb(iobase + VIRTIO_STATUS, VIRTIO_ACK);
    outb(iobase + VIRTIO_STATUS, VIRTIO_ACK | VIRTIO_DRIVER);
    uint32_t offered = inl(iobase + VIRTIO_DEVICE_FEATURES);
    outl(iobase + VIRTIO_GUEST_FEATURES, offered & features);
    return offered & features;
}

void virtio_ready(uint16_t iobase) {
    outb(iobase + VIRTIO_STATUS, VIRTIO_ACK | VIRTIO_DRIVER | VIRTIO_DRIVER_OK);
}

static uint64_t align_up(uint64_t v) {
    return (v + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
}

int virtq_init(struct virtq *q, uint16_t iobase, uint16_t index) {
    outw(iobase + VIRTIO_QUEUE_SELECT, index);
    uint16_t size = inw(iobase + VIRTIO_QUEUE_SIZE);
    if (size == 0)
        return -1;
    uint64_t used_off = align_up(16UL * size + 6 + 2UL * size);
    uint64_t bytes = used_off + align_up(6 + 8UL * size);
    uint64_t phys = pmm_alloc_contig(bytes / PAGE_SIZE);
    if (!phys)
        return -1;
    uint8_t *base = PHYS_TO_VIRT(phys);
    q->iobase = iobase;
    q->index = index;
    q->size = size;
    q->last_used = 0;
    q->desc = (struct virtq_desc *)base;
    q->avail = (volatile uint16_t *)(base + 16UL * size);
    q->used = (volatile uint16_t *)(base + used_off);
    q->used_ring = (volatile struct virtq_used_elem *)(base + used_off + 4);
    outl(iobase + VIRTIO_QUEUE_PFN, phys / PAGE_SIZE);
    return 0;
}

void virtq_submit(struct virtq *q, uint16_t head) {
    uint16_t idx = q->avail[1];
    q->avail[2 + idx % q->size] = head;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    q->avail[1] = idx + 1;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outw(q->iobase + VIRTIO_QUEUE_NOTIFY, q->index);
}

int virtq_poll(struct virtq *q, uint32_t *id, uint32_t *len) {
    if (q->used[1] == q->last_used)
        return 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    volatile struct virtq_used_elem *e = &q->used_ring[q->last_used % q->size];
    if (id)
        *id = e->id;
    if (len)
        *len = e->len;
    q->last_used++;
    return 1;
}

int virtq_pending(struct virtq *q) {
    return q->used[1] != q->last_used;
}

int virtio_irq_attach(struct virtio_irq *v, const struct pci_device *d, uint16_t iobase, irq_handler_t handler) {
    v->iobase = iobase;
    v->seen = 0;
    v->count = 0;
    sem_init(&v->event, 0);
    v->line = pci_irq(d);
    if (v->line < 0 || irq_register((uint8_t)v->line, handler)) {
        v->line = -1;
        return -1;
    }
    return 0;
}

void virtio_irq_handle(struct virtio_irq *v) {
    if (v->line < 0 || !(inb(v->iobase + VIRTIO_ISR) & 1))
        return;
    v->count++;
    v->seen = 1;
    sem_post(&v->event);
    sched_wake_idle();
}

int virtio_irq_active(struct virtio_irq *v) {
    return v->line >= 0 && v->seen && interrupts_enabled();
}
