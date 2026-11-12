#pragma once

#include <stdint.h>
#include <sync/sync.h>
#include <drivers/pci.h>
#include <arch/idt.h>

#define VIRTIO_DEVICE_FEATURES 0x00
#define VIRTIO_GUEST_FEATURES  0x04
#define VIRTIO_QUEUE_PFN       0x08
#define VIRTIO_QUEUE_SIZE      0x0C
#define VIRTIO_QUEUE_SELECT    0x0E
#define VIRTIO_QUEUE_NOTIFY    0x10
#define VIRTIO_STATUS          0x12
#define VIRTIO_ISR             0x13
#define VIRTIO_CONFIG          0x14

#define VIRTIO_ACK       1
#define VIRTIO_DRIVER    2
#define VIRTIO_DRIVER_OK 4
#define VIRTIO_FAILED    128

#define VIRTQ_NEXT  1
#define VIRTQ_WRITE 2

struct virtq_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} __attribute__((packed));

struct virtq_used_elem {
    uint32_t id;
    uint32_t len;
} __attribute__((packed));

struct virtq {
    uint16_t iobase;
    uint16_t index;
    uint16_t size;
    uint16_t last_used;
    struct virtq_desc *desc;
    volatile uint16_t *avail;
    volatile uint16_t *used;
    volatile struct virtq_used_elem *used_ring;
};

struct virtio_irq {
    uint16_t iobase;
    int line;
    volatile int seen;
    volatile uint64_t count;
    semaphore_t event;
};


uint32_t virtio_start(uint16_t iobase, uint32_t features);
void virtio_ready(uint16_t iobase);
int virtq_init(struct virtq *q, uint16_t iobase, uint16_t index);
void virtq_submit(struct virtq *q, uint16_t head);
int virtq_poll(struct virtq *q, uint32_t *id, uint32_t *len);
int virtq_pending(struct virtq *q);
int virtio_irq_attach(struct virtio_irq *v, const struct pci_device *d, uint16_t iobase, irq_handler_t handler);
void virtio_irq_handle(struct virtio_irq *v);
int virtio_irq_active(struct virtio_irq *v);
