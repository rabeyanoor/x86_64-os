#include <drivers/usb.h>
#include <drivers/pci.h>
#include <drivers/input.h>
#include <arch/io.h>
#include <mm/pmm.h>
#include <process/scheduler.h>
#include <lib/string.h>
#include <kernel/printk.h>

#define USBCMD  0x00
#define USBSTS  0x02
#define USBINTR 0x04
#define FRNUM   0x06
#define FRBASE  0x08
#define SOFMOD  0x0C
#define PORTSC  0x10

#define CMD_RUN   0x0001
#define CMD_RESET 0x0002
#define CMD_CF    0x0040
#define CMD_MAXP  0x0080

#define PORT_CONNECT  0x0001
#define PORT_CHANGE   0x0002
#define PORT_ENABLE   0x0004
#define PORT_ENCHANGE 0x0008
#define PORT_LOWSPEED 0x0100
#define PORT_RESET    0x0200

#define TD_ACTIVE  (1u << 23)
#define TD_ERRORS  (0x7Eu << 16)
#define TD_LS      (1u << 26)
#define TD_CERR    (3u << 27)
#define TD_IOC     (1u << 24)

#define PID_SETUP 0x2D
#define PID_IN    0x69
#define PID_OUT   0xE1

#define LINK_TERM 1
#define LINK_QH   2
#define LINK_VF   4

#define MAX_TDS 40
#define HID_AREA 2560

struct td {
    volatile uint32_t link, status, token, buffer;
    uint32_t pad[4];
} __attribute__((packed, aligned(16)));

struct qh {
    volatile uint32_t head, element;
    uint32_t pad[2];
} __attribute__((packed, aligned(16)));

struct hid_field {
    int offset, size;
    int32_t max;
};

struct hid_layout {
    int report_id;
    struct hid_field buttons, x, y;
};

struct hid_state {
    struct hid_layout layout;
    struct qh *qh;
    struct td *td;
    uint8_t *buf;
    int toggle;
    uint8_t last[8];
    struct usb_device *dev;
};

static uint16_t io;
static uint32_t *frames;
static struct qh *control_qh;
static struct td *tds;
static uint8_t *dma;
static struct usb_device devices[USB_MAX_DEVICES];
static int device_count;
static struct hid_state hids[USB_MAX_DEVICES];
static int hid_count;

static uint32_t phys(const volatile void *p) {
    return (uint32_t)VIRT_TO_PHYS((uint64_t)p);
}

static uint32_t token(uint8_t pid, int addr, int ep, int toggle, int len) {
    uint32_t maxlen = len ? (uint32_t)(len - 1) : 0x7FF;
    return (maxlen << 21) | ((uint32_t)toggle << 19) | ((uint32_t)ep << 15) | ((uint32_t)addr << 8) | pid;
}

static int control(int addr, int low_speed, int maxp, uint8_t type, uint8_t req, uint16_t value,
                   uint16_t index, void *data, uint16_t len) {
    uint8_t *setup = dma;
    uint8_t *buffer = dma + 64;
    if (len > 256)
        return -1;
    setup[0] = type;
    setup[1] = req;
    setup[2] = value & 0xFF;
    setup[3] = value >> 8;
    setup[4] = index & 0xFF;
    setup[5] = index >> 8;
    setup[6] = len & 0xFF;
    setup[7] = len >> 8;
    int in = type & 0x80;
    if (!in && len)
        memcpy(buffer, data, len);
    uint32_t base = TD_ACTIVE | TD_CERR | (low_speed ? TD_LS : 0);
    int n = 0;
    tds[n].status = base;
    tds[n].token = token(PID_SETUP, addr, 0, 0, 8);
    tds[n].buffer = phys(setup);
    n++;
    int toggle = 1;
    for (int off = 0; off < len && n < MAX_TDS - 1; off += maxp) {
        int chunk = len - off < maxp ? len - off : maxp;
        tds[n].status = base;
        tds[n].token = token(in ? PID_IN : PID_OUT, addr, 0, toggle, chunk);
        tds[n].buffer = phys(buffer + off);
        toggle ^= 1;
        n++;
    }
    tds[n].status = base | TD_IOC;
    tds[n].token = token(in || !len ? (len ? PID_OUT : PID_IN) : PID_IN, addr, 0, 1, 0);
    tds[n].buffer = 0;
    n++;
    for (int i = 0; i < n; i++)
        tds[i].link = i + 1 < n ? phys(&tds[i + 1]) | LINK_VF : LINK_TERM;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    control_qh->element = phys(&tds[0]);
    int result = -1;
    for (int waited = 0; waited < 1000; waited++) {
        int busy = 0, failed = 0;
        for (int i = 0; i < n; i++) {
            if (tds[i].status & TD_ACTIVE)
                busy = 1;
            else if (tds[i].status & TD_ERRORS)
                failed = 1;
        }
        if (failed)
            break;
        if (!busy) {
            result = 0;
            break;
        }
        sleep(1);
    }
    control_qh->element = LINK_TERM;
    if (result == 0 && in && len) {
        int got = 0;
        for (int i = 1; i < n - 1; i++)
            got += ((tds[i].status + 1) & 0x7FF);
        memcpy(data, buffer, got < len ? got : len);
        return got;
    }
    return result;
}

static int get_descriptor(struct usb_device *d, int type, int index, void *out, int len) {
    return control(d->addr, d->low_speed, d->max_packet, 0x80, 6, (uint16_t)(type << 8 | index), 0x0409 * (type == 3 && index), out, (uint16_t)len);
}

static void read_string(struct usb_device *d, int index, char *out, int size) {
    out[0] = 0;
    if (!index)
        return;
    uint8_t buf[64];
    int n = get_descriptor(d, 3, index, buf, sizeof buf);
    if (n < 2)
        return;
    int chars = (buf[0] - 2) / 2, k = 0;
    for (int i = 0; i < chars && k < size - 1 && 2 + i * 2 < n; i++) {
        uint8_t c = buf[2 + i * 2];
        out[k++] = c >= 32 && c < 127 ? (char)c : '?';
    }
    out[k] = 0;
}

static void port_reset(int port) {
    uint16_t reg = io + PORTSC + port * 2;
    outw(reg, PORT_RESET);
    sleep(60);
    outw(reg, 0);
    sleep(10);
    for (int i = 0; i < 10; i++) {
        uint16_t s = inw(reg);
        if (!(s & PORT_CONNECT))
            return;
        if (s & PORT_ENABLE)
            return;
        outw(reg, PORT_ENABLE | PORT_CHANGE | PORT_ENCHANGE);
        sleep(10);
    }
}

static int parse_report(const uint8_t *r, int len, struct hid_layout *out) {
    uint32_t page = 0, size = 0, count = 0, usage_min = 0, usage_max = 0;
    int32_t logical_max = 0;
    uint32_t usages[16];
    int nusages = 0, bit = 0, absolute = 0;
    memset(out, 0, sizeof *out);
    for (int i = 0; i < len;) {
        uint8_t prefix = r[i];
        if (prefix == 0xFE) {
            i += 3 + (i + 1 < len ? r[i + 1] : 0);
            continue;
        }
        int n = (prefix & 3) == 3 ? 4 : prefix & 3;
        if (i + 1 + n > len)
            break;
        uint32_t value = 0;
        for (int k = 0; k < n; k++)
            value |= (uint32_t)r[i + 1 + k] << (8 * k);
        int32_t svalue = n == 1 ? (int8_t)value : n == 2 ? (int16_t)value : (int32_t)value;
        int type = (prefix >> 2) & 3, tag = prefix >> 4;
        i += 1 + n;
        if (type == 1) {
            if (tag == 0) page = value;
            else if (tag == 2) logical_max = svalue;
            else if (tag == 7) size = value;
            else if (tag == 8) {
                if (out->report_id && out->report_id != (int)value)
                    break;
                out->report_id = (int)value;
                if (bit == 0)
                    bit = 8;
            } else if (tag == 9) count = value;
        } else if (type == 2) {
            if (tag == 0 && nusages < 16) usages[nusages++] = value & 0xFFFF;
            else if (tag == 1) usage_min = value;
            else if (tag == 2) usage_max = value;
        } else if (type == 0) {
            if (tag == 8 && !(value & 1)) {
                for (uint32_t f = 0; f < count; f++) {
                    uint32_t usage = f < (uint32_t)nusages ? usages[f] : nusages ? usages[nusages - 1] : usage_min + f;
                    int at = bit + (int)(f * size);
                    if (page == 9 && !out->buttons.size) {
                        out->buttons = (struct hid_field){ at, (int)(count * size), 0 };
                    } else if (page == 1 && (usage == 0x30 || usage == 0x31)) {
                        struct hid_field *fld = usage == 0x30 ? &out->x : &out->y;
                        *fld = (struct hid_field){ at, (int)size, logical_max };
                        absolute = !(value & 4);
                    }
                }
            }
            if (tag == 8)
                bit += (int)(size * count);
            nusages = 0;
            usage_min = usage_max = 0;
        }
    }
    return absolute && out->x.size && out->y.size && out->x.max > 0 && out->y.max > 0 ? 0 : -1;
}

static uint32_t bits(const uint8_t *buf, int offset, int size) {
    uint32_t v = 0;
    for (int i = 0; i < size && i < 32; i++)
        if (buf[(offset + i) / 8] & (1 << ((offset + i) % 8)))
            v |= 1u << i;
    return v;
}

static void setup_hid(struct usb_device *d) {
    if (hid_count >= 8 || !d->int_ep)
        return;
    struct hid_state *h = &hids[hid_count];
    if (d->hid == USB_HID_TABLET) {
        uint8_t report[256];
        int n = control(d->addr, d->low_speed, d->max_packet, 0x81, 6, 0x2200, d->iface, report, sizeof report);
        if (n <= 0 || parse_report(report, n, &h->layout)) {
            d->hid = USB_HID_NONE;
            return;
        }
        control(d->addr, d->low_speed, d->max_packet, 0x21, 0x0A, 0, d->iface, 0, 0);
    } else {
        control(d->addr, d->low_speed, d->max_packet, 0x21, 0x0B, 0, d->iface, 0, 0);
        control(d->addr, d->low_speed, d->max_packet, 0x21, 0x0A, 0, d->iface, 0, 0);
    }
    h->dev = d;
    h->qh = (struct qh *)(dma + HID_AREA + hid_count * 128);
    h->td = (struct td *)(dma + HID_AREA + hid_count * 128 + 32);
    h->buf = dma + HID_AREA + hid_count * 128 + 64;
    h->toggle = 0;
    h->td->link = LINK_TERM;
    h->td->status = TD_ACTIVE | TD_CERR | (d->low_speed ? TD_LS : 0);
    h->td->token = token(PID_IN, d->addr, d->int_ep & 0x0F, 0, d->int_maxp > 8 ? 8 : d->int_maxp);
    h->td->buffer = phys(h->buf);
    uint32_t next = hid_count ? phys(hids[hid_count - 1].qh) | LINK_QH : phys(control_qh) | LINK_QH;
    h->qh->head = next;
    h->qh->element = phys(h->td);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    for (int i = 0; i < 1024; i++)
        frames[i] = phys(h->qh) | LINK_QH;
    hid_count++;
}

static int enumerate(int port) {
    if (device_count >= USB_MAX_DEVICES)
        return -1;
    uint16_t s = inw(io + PORTSC + port * 2);
    if (!(s & PORT_CONNECT))
        return -1;
    port_reset(port);
    s = inw(io + PORTSC + port * 2);
    if (!(s & PORT_ENABLE))
        return -1;
    struct usb_device *d = &devices[device_count];
    memset(d, 0, sizeof *d);
    d->port = port + 1;
    d->low_speed = (s & PORT_LOWSPEED) != 0;
    d->max_packet = 8;
    uint8_t desc[256];
    if (get_descriptor(d, 1, 0, desc, 8) < 8)
        return -1;
    d->max_packet = desc[7] ? desc[7] : 8;
    int addr = device_count + 1;
    if (control(0, d->low_speed, d->max_packet, 0x00, 5, (uint16_t)addr, 0, 0, 0) < 0)
        return -1;
    sleep(5);
    d->addr = addr;
    if (get_descriptor(d, 1, 0, desc, 18) < 18)
        return -1;
    d->vendor = (uint16_t)(desc[8] | desc[9] << 8);
    d->product = (uint16_t)(desc[10] | desc[11] << 8);
    d->cls = desc[4];
    int imaker = desc[14], iproduct = desc[15];
    int total = get_descriptor(d, 2, 0, desc, 9) >= 9 ? (desc[2] | desc[3] << 8) : 0;
    if (total > (int)sizeof desc)
        total = sizeof desc;
    if (total < 9 || get_descriptor(d, 2, 0, desc, total) < total)
        return -1;
    int config = desc[5];
    for (int off = 0; off + 2 <= total && desc[off] >= 2 && off + desc[off] <= total; off += desc[off]) {
        if (desc[off + 1] == 4 && desc[off] >= 9 && !d->hid) {
            d->cls = desc[off + 5];
            d->subclass = desc[off + 6];
            d->protocol = desc[off + 7];
            d->iface = desc[off + 2];
            if (d->cls == 3 && d->subclass == 1)
                d->hid = d->protocol == 1 ? USB_HID_KEYBOARD : d->protocol == 2 ? USB_HID_MOUSE : USB_HID_NONE;
            else if (d->cls == 3)
                d->hid = USB_HID_TABLET;
        } else if (desc[off + 1] == 5 && desc[off] >= 7 && (desc[off + 2] & 0x80) && (desc[off + 3] & 3) == 3 && !d->int_ep) {
            d->int_ep = desc[off + 2];
            d->int_maxp = desc[off + 4] | desc[off + 5] << 8;
        }
    }
    read_string(d, iproduct, d->product_name, sizeof d->product_name);
    read_string(d, imaker, d->manufacturer, sizeof d->manufacturer);
    if (control(d->addr, d->low_speed, d->max_packet, 0x00, 9, (uint16_t)config, 0, 0, 0) < 0)
        return -1;
    d->used = 1;
    device_count++;
    if (d->hid)
        setup_hid(d);
    kprintf("[OK] USB device %d: %04x:%04x %s\n", d->addr, d->vendor, d->product,
            d->product_name[0] ? d->product_name : "(no name)");
    return 0;
}

static const char normal[] = "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\#;'`,./";
static const char shifted[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b\t _+{}|~:\"~<>?";

static int usage_to_key(uint8_t usage, uint8_t mods) {
    if (usage >= 0x04 && usage <= 0x38) {
        char c = (mods & 0x22) ? shifted[usage - 4] : normal[usage - 4];
        if ((mods & 0x11) && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
            c &= 0x1F;
        return (uint8_t)c;
    }
    switch (usage) {
    case 0x3A: return KEY_F1;
    case 0x3B: return KEY_F2;
    case 0x3C: return KEY_F3;
    case 0x3D: return KEY_F4;
    case 0x3E: return KEY_F5;
    case 0x3F: return KEY_F6;
    case 0x40: return KEY_F7;
    case 0x41: return KEY_F8;
    case 0x42: return KEY_F9;
    case 0x43: return KEY_F10;
    case 0x46: return KEY_PRINT;
    case 0x4F: return KEY_RIGHT;
    case 0x50: return KEY_LEFT;
    case 0x51: return KEY_DOWN;
    case 0x52: return KEY_UP;
    }
    return 0;
}

static void keyboard_report(struct hid_state *h, const uint8_t *r) {
    for (int i = 2; i < 8; i++) {
        if (!r[i])
            continue;
        int seen = 0;
        for (int j = 2; j < 8; j++)
            seen |= h->last[j] == r[i];
        if (seen)
            continue;
        int key = usage_to_key(r[i], r[0]);
        if (key) {
            struct input_event ev = { .type = INPUT_KEY, .key = (uint16_t)key, .pressed = true };
            input_push(&ev);
        }
    }
    memcpy(h->last, r, 8);
}

static void mouse_report(const uint8_t *r) {
    struct input_event ev = { .type = INPUT_MOUSE, .buttons = r[0] & 7,
                              .dx = (int8_t)r[1], .dy = (int8_t)r[2] };
    input_push(&ev);
}

static void tablet_report(struct hid_state *h, const uint8_t *r, int len) {
    struct hid_layout *l = &h->layout;
    if (l->report_id && r[0] != l->report_id)
        return;
    if ((l->x.offset + l->x.size + 7) / 8 > len || (l->y.offset + l->y.size + 7) / 8 > len)
        return;
    uint32_t x = bits(r, l->x.offset, l->x.size), y = bits(r, l->y.offset, l->y.size);
    if (x > (uint32_t)l->x.max) x = (uint32_t)l->x.max;
    if (y > (uint32_t)l->y.max) y = (uint32_t)l->y.max;
    struct input_event ev = { .type = INPUT_MOUSE, .absolute = 1,
                              .buttons = (uint8_t)(l->buttons.size ? bits(r, l->buttons.offset, l->buttons.size > 3 ? 3 : l->buttons.size) : 0),
                              .x = (uint16_t)(x * 65535u / (uint32_t)l->x.max),
                              .y = (uint16_t)(y * 65535u / (uint32_t)l->y.max) };
    input_push(&ev);
}

static void usbd(void *arg) {
    (void)arg;
    for (;;) {
        for (int i = 0; i < hid_count; i++) {
            struct hid_state *h = &hids[i];
            uint32_t st = h->td->status;
            if (st & TD_ACTIVE)
                continue;
            if (!(st & TD_ERRORS)) {
                if (h->dev->hid == USB_HID_KEYBOARD)
                    keyboard_report(h, h->buf);
                else if (h->dev->hid == USB_HID_MOUSE)
                    mouse_report(h->buf);
                else if (h->dev->hid == USB_HID_TABLET)
                    tablet_report(h, h->buf, (int)((st + 1) & 0x7FF));
                h->toggle ^= 1;
            }
            int len = h->dev->int_maxp > 8 ? 8 : h->dev->int_maxp;
            h->td->token = token(PID_IN, h->dev->addr, h->dev->int_ep & 0x0F, h->toggle, len);
            h->td->status = TD_ACTIVE | TD_CERR | (h->dev->low_speed ? TD_LS : 0);
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            h->qh->element = phys(h->td);
        }
        sleep(8);
    }
}

int usb_init(void) {
    struct pci_device d;
    if (!pci_find_class(0x0C, 0x03, 0x00, 0, &d))
        return -1;
    uint32_t bar = pci_bar(&d, 4);
    if (!(bar & 1))
        return -1;
    io = bar & 0xFFFC;
    pci_write(&d, 0xC0, 0x8F00);
    pci_enable(&d);
    uint64_t fphys = pmm_alloc();
    uint64_t dphys = pmm_alloc();
    if (!fphys || !dphys || fphys >= 0x100000000ULL || dphys >= 0x100000000ULL)
        return -1;
    frames = PHYS_TO_VIRT(fphys);
    dma = PHYS_TO_VIRT(dphys);
    control_qh = (struct qh *)(dma + 1088);
    tds = (struct td *)(dma + 1120);
    control_qh->head = LINK_TERM;
    control_qh->element = LINK_TERM;
    outw(io + USBCMD, CMD_RESET);
    sleep(20);
    outw(io + USBCMD, 0);
    for (int i = 0; i < 1024; i++)
        frames[i] = phys(control_qh) | LINK_QH;
    outw(io + USBINTR, 0);
    outl(io + FRBASE, (uint32_t)fphys);
    outw(io + FRNUM, 0);
    outb(io + SOFMOD, 0x40);
    outw(io + USBSTS, 0xFFFF);
    outw(io + USBCMD, CMD_RUN | CMD_CF | CMD_MAXP);
    sleep(10);
    for (int port = 0; port < 2; port++)
        enumerate(port);
    kprintf("[OK] USB: UHCI controller, %d device%s\n", device_count, device_count == 1 ? "" : "s");
    if (hid_count)
        thread_create("usbd", usbd, 0);
    return 0;
}

const struct usb_device *usb_get(int index) {
    return index >= 0 && index < device_count ? &devices[index] : 0;
}
