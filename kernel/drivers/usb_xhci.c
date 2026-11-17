#include <drivers/usb.h>
#include <drivers/pci.h>
#include <drivers/timer.h>
#include <mm/mmio.h>
#include <mm/pmm.h>
#include <process/scheduler.h>
#include <lib/string.h>
#include <kernel/printk.h>

#define CAP_LENGTH  0x00
#define CAP_HCS1    0x04
#define CAP_HCS2    0x08
#define CAP_HCC1    0x10
#define CAP_DBOFF   0x14
#define CAP_RTSOFF  0x18

#define OP_USBCMD   0x00
#define OP_USBSTS   0x04
#define OP_CRCR     0x18
#define OP_DCBAAP   0x30
#define OP_CONFIG   0x38
#define OP_PORTSC   0x400

#define CMD_RUN     (1u << 0)
#define CMD_RESET   (1u << 1)
#define STS_HALTED  (1u << 0)
#define STS_NOT_READY (1u << 11)

#define PORT_CONNECT (1u << 0)
#define PORT_ENABLED (1u << 1)
#define PORT_RESET   (1u << 4)
#define PORT_POWER   (1u << 9)
#define PORT_CHANGES (0x7Fu << 17)
#define PORT_KEEP    0x0E00C3E0u

#define TRB_NORMAL     1
#define TRB_SETUP      2
#define TRB_DATA       3
#define TRB_STATUS     4
#define TRB_LINK       6
#define TRB_ENABLE     9
#define TRB_ADDRESS    11
#define TRB_CONFIGURE  12
#define TRB_EVALUATE   13
#define TRB_TRANSFER   32
#define TRB_COMPLETE   33

#define TRB_CYCLE (1u << 0)
#define TRB_TOGGLE (1u << 1)
#define TRB_ISP   (1u << 2)
#define TRB_IOC   (1u << 5)
#define TRB_IDT   (1u << 6)

#define RING_SIZE 256
#define MAX_SLOTS 8

struct trb {
    uint64_t param;
    uint32_t status;
    uint32_t control;
};

struct ring {
    struct trb *trb;
    uint64_t phys;
    int index, cycle;
};

struct hid_port {
    struct usb_hid hid;
    int slot, dci;
    struct ring ring;
    uint8_t *buf;
    uint64_t buf_phys;
    int len;
};

static volatile uint8_t *cap, *op, *rt, *db;
static int ctx_size, max_ports, slots_on;
static uint64_t *dcbaa;
static struct ring cmd_ring, event_ring;
static struct ring ep0[MAX_SLOTS + 1];
static uint8_t *dev_ctx[MAX_SLOTS + 1];
static uint8_t *in_ctx;
static uint64_t in_ctx_phys;
static uint8_t *dma;
static uint64_t dma_phys;
static struct hid_port hids[USB_MAX_DEVICES];
static int hid_count, device_count;

static uint32_t rd(volatile uint8_t *base, uint32_t off) {
    return *(volatile uint32_t *)(base + off);
}

static void wr(volatile uint8_t *base, uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(base + off) = v;
}

static void wr64(volatile uint8_t *base, uint32_t off, uint64_t v) {
    wr(base, off, (uint32_t)v);
    wr(base, off + 4, (uint32_t)(v >> 32));
}

static void *page(uint64_t *phys) {
    uint64_t p = pmm_alloc();
    if (!p)
        return 0;
    if (phys)
        *phys = p;
    void *v = PHYS_TO_VIRT(p);
    memset(v, 0, PAGE_SIZE);
    return v;
}

static int ring_init(struct ring *r, int link) {
    r->trb = page(&r->phys);
    if (!r->trb)
        return -1;
    r->index = 0;
    r->cycle = 1;
    if (link) {
        r->trb[RING_SIZE - 1].param = r->phys;
        r->trb[RING_SIZE - 1].control = TRB_LINK << 10 | TRB_TOGGLE;
    }
    return 0;
}

static uint64_t ring_push(struct ring *r, uint64_t param, uint32_t status, uint32_t control) {
    struct trb *t = &r->trb[r->index];
    uint64_t at = r->phys + (uint64_t)r->index * sizeof *t;
    t->param = param;
    t->status = status;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    t->control = (control & ~TRB_CYCLE) | (uint32_t)r->cycle;
    if (++r->index == RING_SIZE - 1) {
        struct trb *link = &r->trb[RING_SIZE - 1];
        link->control = (link->control & ~TRB_CYCLE) | (uint32_t)r->cycle;
        r->index = 0;
        r->cycle ^= 1;
    }
    return at;
}

static void doorbell(int slot, int target) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    wr(db, (uint32_t)slot * 4, (uint32_t)target);
}

static struct trb *event_peek(void) {
    struct trb *e = &event_ring.trb[event_ring.index];
    if ((e->control & TRB_CYCLE) != (uint32_t)event_ring.cycle)
        return 0;
    return e;
}

static void event_pop(void) {
    if (++event_ring.index == RING_SIZE) {
        event_ring.index = 0;
        event_ring.cycle ^= 1;
    }
    wr64(rt, 0x20 + 0x18, (event_ring.phys + (uint64_t)event_ring.index * sizeof(struct trb)) | (1u << 3));
}

static int wait_event(int type, uint64_t match, int slot, struct trb *out) {
    uint64_t end = uptime_ms() + 1000;
    while (uptime_ms() < end) {
        struct trb *e = event_peek();
        if (!e) {
            asm volatile ("pause");
            continue;
        }
        struct trb copy = *e;
        event_pop();
        int t = (copy.control >> 10) & 0x3F;
        if (t == type && (type == TRB_COMPLETE ? copy.param == match : (int)(copy.control >> 24) == slot)) {
            if (out)
                *out = copy;
            int code = copy.status >> 24;
            return code == 1 || code == 13 ? 0 : -code;
        }
    }
    return -1000;
}

static int command(uint64_t param, uint32_t control, struct trb *out) {
    uint64_t at = ring_push(&cmd_ring, param, 0, control);
    doorbell(0, 0);
    return wait_event(TRB_COMPLETE, at, 0, out);
}

static uint32_t *ctx(uint8_t *base, int index) {
    return (uint32_t *)(base + (uint64_t)index * (uint64_t)ctx_size);
}

static void ep0_recover(int slot) {
    struct ring *r = &ep0[slot];
    command(0, 14u << 10 | 1u << 16 | (uint32_t)slot << 24, 0);
    command((r->phys + (uint64_t)r->index * sizeof(struct trb)) | (uint64_t)r->cycle,
            16u << 10 | 1u << 16 | (uint32_t)slot << 24, 0);
}

static int control_transfer(int slot, uint8_t type, uint8_t req, uint16_t value, uint16_t index, void *data,
                            uint16_t len) {
    if (len > 1024)
        return -1;
    int in = type & 0x80;
    uint64_t setup = (uint64_t)type | (uint64_t)req << 8 | (uint64_t)value << 16 | (uint64_t)index << 32 |
                     (uint64_t)len << 48;
    uint32_t trt = len ? (in ? 3u : 2u) : 0u;
    struct ring *r = &ep0[slot];
    if (!in && len)
        memcpy(dma, data, len);
    uint64_t data_at = 0;
    ring_push(r, setup, 8, TRB_SETUP << 10 | TRB_IDT | trt << 16);
    if (len)
        data_at = ring_push(r, dma_phys, len, TRB_DATA << 10 | TRB_ISP | (in ? 1u << 16 : 0));
    uint64_t status_at = ring_push(r, 0, 0, TRB_STATUS << 10 | TRB_IOC | (in && len ? 0 : 1u << 16));
    doorbell(slot, 1);
    int residual = 0;
    for (;;) {
        struct trb ev;
        if (wait_event(TRB_TRANSFER, 0, slot, &ev)) {
            ep0_recover(slot);
            return -1;
        }
        if (data_at && ev.param == data_at)
            residual = (int)(ev.status & 0xFFFFFF);
        if (ev.param == status_at)
            break;
    }
    if (in && len) {
        int got = len - residual;
        if (got < 0)
            got = 0;
        memcpy(data, dma, (uint64_t)got);
        return got;
    }
    return 0;
}

static int get_descriptor(int slot, int type, int index, void *out, int len) {
    return control_transfer(slot, 0x80, 6, (uint16_t)(type << 8 | index), (uint16_t)(0x0409 * (type == 3 && index)),
                            out, (uint16_t)len);
}

static void read_string(int slot, int index, char *out, int size) {
    out[0] = 0;
    if (!index)
        return;
    uint8_t buf[64];
    usb_string(buf, get_descriptor(slot, 3, index, buf, sizeof buf), out, size);
}

static void port_reset(int port) {
    uint32_t off = OP_PORTSC + (uint32_t)port * 0x10;
    uint32_t s = rd(op, off);
    if (!(s & PORT_POWER)) {
        wr(op, off, PORT_POWER);
        sleep(20);
        s = rd(op, off);
    }
    if (s & PORT_ENABLED)
        return;
    wr(op, off, (s & PORT_KEEP) | PORT_RESET);
    for (int i = 0; i < 50; i++) {
        sleep(2);
        s = rd(op, off);
        if (!(s & PORT_RESET) && (s & (1u << 21)))
            break;
    }
    wr(op, off, (rd(op, off) & PORT_KEEP) | PORT_CHANGES);
    sleep(10);
}

static int ep0_packet(int speed) {
    return speed == 4 ? 512 : speed == 3 ? 64 : 8;
}

static int interval_for(int speed, int b) {
    if (speed >= 3)
        return b < 1 ? 0 : b > 16 ? 15 : b - 1;
    int units = (b < 1 ? 1 : b) * 8, e = 0;
    while ((1 << (e + 1)) <= units)
        e++;
    return e < 3 ? 3 : e > 10 ? 10 : e;
}

static int address_device(int port, int speed, int *slot_out) {
    struct trb ev;
    if (command(0, TRB_ENABLE << 10, &ev))
        return -1;
    int slot = (int)(ev.control >> 24);
    if (slot < 1 || slot > MAX_SLOTS)
        return -1;
    if (!dev_ctx[slot]) {
        uint64_t p = 0;
        dev_ctx[slot] = page(&p);
        if (!dev_ctx[slot] || ring_init(&ep0[slot], 1))
            return -1;
        dcbaa[slot] = p;
    }
    memset(in_ctx, 0, PAGE_SIZE);
    ctx(in_ctx, 0)[1] = 3;
    uint32_t *sc = ctx(in_ctx, 1);
    sc[0] = (uint32_t)speed << 20 | 1u << 27;
    sc[1] = (uint32_t)(port + 1) << 16;
    uint32_t *ep = ctx(in_ctx, 2);
    ep[1] = 3u << 1 | 4u << 3 | (uint32_t)ep0_packet(speed) << 16;
    ep[2] = (uint32_t)ep0[slot].phys | 1;
    ep[3] = (uint32_t)(ep0[slot].phys >> 32);
    ep[4] = 8;
    if (command(in_ctx_phys, TRB_ADDRESS << 10 | (uint32_t)slot << 24, 0))
        return -1;
    *slot_out = slot;
    return 0;
}

static void set_packet_size(int slot, int size) {
    memset(in_ctx, 0, PAGE_SIZE);
    ctx(in_ctx, 0)[1] = 2;
    memcpy(ctx(in_ctx, 2), ctx(dev_ctx[slot], 1), (uint64_t)ctx_size);
    uint32_t *ep = ctx(in_ctx, 2);
    ep[1] = (ep[1] & 0xFFFF) | (uint32_t)size << 16;
    command(in_ctx_phys, TRB_EVALUATE << 10 | (uint32_t)slot << 24, 0);
}

static int configure_interrupt(int slot, struct usb_device *d, struct hid_port *h) {
    int dci = (d->int_ep & 0x0F) * 2 + 1;
    if (ring_init(&h->ring, 1))
        return -1;
    memset(in_ctx, 0, PAGE_SIZE);
    ctx(in_ctx, 0)[1] = 1u | 1u << dci;
    memcpy(ctx(in_ctx, 1), ctx(dev_ctx[slot], 0), (uint64_t)ctx_size);
    uint32_t *sc = ctx(in_ctx, 1);
    uint32_t entries = (sc[0] >> 27) & 0x1F;
    if ((uint32_t)dci > entries)
        sc[0] = (sc[0] & ~(0x1Fu << 27)) | (uint32_t)dci << 27;
    sc[3] = 0;
    uint32_t *ep = ctx(in_ctx, dci + 1);
    int maxp = d->int_maxp ? d->int_maxp : 8;
    ep[0] = (uint32_t)interval_for(d->speed, d->int_interval) << 16;
    ep[1] = 3u << 1 | 7u << 3 | (uint32_t)maxp << 16;
    ep[2] = (uint32_t)h->ring.phys | 1;
    ep[3] = (uint32_t)(h->ring.phys >> 32);
    ep[4] = (uint32_t)maxp | (uint32_t)maxp << 16;
    if (command(in_ctx_phys, TRB_CONFIGURE << 10 | (uint32_t)slot << 24, 0))
        return -1;
    h->slot = slot;
    h->dci = dci;
    h->len = maxp > 64 ? 64 : maxp;
    h->buf = page(&h->buf_phys);
    return h->buf ? 0 : -1;
}

static void queue_report(struct hid_port *h) {
    ring_push(&h->ring, h->buf_phys, (uint32_t)h->len, TRB_NORMAL << 10 | TRB_IOC | TRB_ISP);
    doorbell(h->slot, h->dci);
}

static void setup_hid(int slot, struct usb_device *d) {
    if (hid_count >= USB_MAX_DEVICES || !d->int_ep)
        return;
    struct hid_port *h = &hids[hid_count];
    memset(h, 0, sizeof *h);
    if (d->hid == USB_HID_TABLET) {
        uint8_t report[256];
        int n = control_transfer(slot, 0x81, 6, 0x2200, d->iface, report, sizeof report);
        if (n <= 0 || usb_hid_layout(report, n, &h->hid.layout)) {
            d->hid = USB_HID_NONE;
            return;
        }
        control_transfer(slot, 0x21, 0x0A, 0, d->iface, 0, 0);
    } else {
        control_transfer(slot, 0x21, 0x0B, 0, d->iface, 0, 0);
        control_transfer(slot, 0x21, 0x0A, 0, d->iface, 0, 0);
    }
    if (configure_interrupt(slot, d, h))
        return;
    h->hid.dev = d;
    hid_count++;
}

static int enumerate(int port) {
    uint32_t s = rd(op, OP_PORTSC + (uint32_t)port * 0x10);
    if (!(s & PORT_CONNECT))
        return -1;
    port_reset(port);
    s = rd(op, OP_PORTSC + (uint32_t)port * 0x10);
    if (!(s & PORT_ENABLED))
        return -1;
    int speed = (int)((s >> 10) & 0xF);
    struct usb_device *d = usb_new_device();
    if (!d)
        return -1;
    int slot;
    if (address_device(port, speed, &slot))
        return -1;
    d->addr = slot;
    d->port = port + 1;
    d->speed = speed;
    d->low_speed = speed == 2;
    uint8_t desc[256];
    if (get_descriptor(slot, 1, 0, desc, 8) < 8)
        return -1;
    d->max_packet = speed == 4 ? 1 << desc[7] : desc[7];
    if (speed <= 2 && desc[7] && desc[7] != ep0_packet(speed))
        set_packet_size(slot, desc[7]);
    if (get_descriptor(slot, 1, 0, desc, 18) < 18)
        return -1;
    d->vendor = (uint16_t)(desc[8] | desc[9] << 8);
    d->product = (uint16_t)(desc[10] | desc[11] << 8);
    d->cls = desc[4];
    int imaker = desc[14], iproduct = desc[15];
    int total = get_descriptor(slot, 2, 0, desc, 9) >= 9 ? (desc[2] | desc[3] << 8) : 0;
    if (total > (int)sizeof desc)
        total = sizeof desc;
    if (total < 9 || get_descriptor(slot, 2, 0, desc, total) < total)
        return -1;
    int config = usb_parse_config(d, desc, total);
    read_string(slot, iproduct, d->product_name, sizeof d->product_name);
    read_string(slot, imaker, d->manufacturer, sizeof d->manufacturer);
    if (control_transfer(slot, 0x00, 9, (uint16_t)config, 0, 0, 0) < 0)
        return -1;
    device_count++;
    usb_add_device(d);
    if (d->hid)
        setup_hid(slot, d);
    return 0;
}

static void xhcid(void *arg) {
    (void)arg;
    for (int i = 0; i < hid_count; i++)
        queue_report(&hids[i]);
    for (;;) {
        struct trb *e;
        while ((e = event_peek())) {
            struct trb copy = *e;
            event_pop();
            if (((copy.control >> 10) & 0x3F) != TRB_TRANSFER)
                continue;
            int slot = (int)(copy.control >> 24), dci = (int)((copy.control >> 16) & 0x1F);
            int code = (int)(copy.status >> 24);
            for (int i = 0; i < hid_count; i++) {
                struct hid_port *h = &hids[i];
                if (h->slot != slot || h->dci != dci)
                    continue;
                if (code == 1 || code == 13)
                    usb_hid_input(&h->hid, h->buf, h->len - (int)(copy.status & 0xFFFFFF));
                queue_report(h);
            }
        }
        sleep(8);
    }
}

static void bios_handoff(void) {
    uint32_t off = (rd(cap, CAP_HCC1) >> 16) << 2;
    for (int guard = 0; off && guard < 64; guard++) {
        uint32_t v = rd(cap, off);
        if ((v & 0xFF) == 1) {
            wr(cap, off, v | 1u << 24);
            uint64_t end = uptime_ms() + 1000;
            while ((rd(cap, off) & (1u << 16)) && uptime_ms() < end)
                sleep(1);
            wr(cap, off + 4, 0xE0000000u);
            return;
        }
        uint32_t next = (v >> 8) & 0xFF;
        off = next ? off + (next << 2) : 0;
    }
}

int xhci_init(void) {
    struct pci_device dev;
    if (!pci_find_class(0x0C, 0x03, 0x30, 0, &dev))
        return -1;
    pci_enable(&dev);
    uint32_t bar0 = pci_bar(&dev, 0);
    uint64_t phys = (bar0 & ~0xFULL) | ((bar0 & 0x6) == 0x4 ? (uint64_t)pci_bar(&dev, 1) << 32 : 0);
    cap = phys ? mmio_map(phys, 0x10000) : 0;
    if (!cap)
        return -1;
    op = cap + (rd(cap, CAP_LENGTH) & 0xFF);
    rt = cap + (rd(cap, CAP_RTSOFF) & ~0x1Fu);
    db = cap + (rd(cap, CAP_DBOFF) & ~0x3u);
    uint32_t hcs1 = rd(cap, CAP_HCS1), hcs2 = rd(cap, CAP_HCS2);
    max_ports = (int)(hcs1 >> 24);
    slots_on = (int)(hcs1 & 0xFF) < MAX_SLOTS ? (int)(hcs1 & 0xFF) : MAX_SLOTS;
    ctx_size = (rd(cap, CAP_HCC1) & (1u << 2)) ? 64 : 32;
    bios_handoff();
    wr(op, OP_USBCMD, rd(op, OP_USBCMD) & ~CMD_RUN);
    uint64_t end = uptime_ms() + 1000;
    while (!(rd(op, OP_USBSTS) & STS_HALTED) && uptime_ms() < end)
        sleep(1);
    wr(op, OP_USBCMD, CMD_RESET);
    end = uptime_ms() + 1000;
    while ((rd(op, OP_USBCMD) & CMD_RESET) || (rd(op, OP_USBSTS) & STS_NOT_READY)) {
        if (uptime_ms() > end) {
            kprintf("[WARN] USB: xHCI controller did not reset\n");
            return -1;
        }
        sleep(1);
    }
    wr(op, OP_CONFIG, (uint32_t)slots_on);
    uint64_t dcbaa_phys = 0;
    dcbaa = page(&dcbaa_phys);
    in_ctx = page(&in_ctx_phys);
    dma = page(&dma_phys);
    if (!dcbaa || !in_ctx || !dma || ring_init(&cmd_ring, 1) || ring_init(&event_ring, 0))
        return -1;
    int scratch = (int)(((hcs2 >> 21) & 0x1F) << 5 | ((hcs2 >> 27) & 0x1F));
    if (scratch) {
        uint64_t list_phys = 0;
        uint64_t *list = page(&list_phys);
        if (!list || scratch > 512)
            return -1;
        for (int i = 0; i < scratch; i++) {
            uint64_t p = 0;
            if (!page(&p))
                return -1;
            list[i] = p;
        }
        dcbaa[0] = list_phys;
    }
    wr64(op, OP_DCBAAP, dcbaa_phys);
    wr64(op, OP_CRCR, cmd_ring.phys | 1);
    uint64_t erst_phys = 0;
    uint64_t *erst = page(&erst_phys);
    if (!erst)
        return -1;
    erst[0] = event_ring.phys;
    erst[1] = RING_SIZE;
    wr(rt, 0x20 + 0x08, 1);
    wr64(rt, 0x20 + 0x18, event_ring.phys);
    wr64(rt, 0x20 + 0x10, erst_phys);
    wr(rt, 0x20, 0);
    wr(op, OP_USBCMD, CMD_RUN);
    end = uptime_ms() + 1000;
    while ((rd(op, OP_USBSTS) & STS_HALTED) && uptime_ms() < end)
        sleep(1);
    sleep(50);
    for (int port = 0; port < max_ports && port < 32; port++)
        enumerate(port);
    kprintf("[OK] USB: xHCI controller, %d port%s, %d device%s\n", max_ports, max_ports == 1 ? "" : "s", device_count,
            device_count == 1 ? "" : "s");
    if (hid_count)
        thread_create("xhcid", xhcid, 0);
    return 0;
}
