#include <drivers/usb.h>
#include <drivers/input.h>
#include <kernel/printk.h>
#include <lib/string.h>

static struct usb_device devices[USB_MAX_DEVICES];
static int device_count;

struct usb_device *usb_new_device(void) {
    if (device_count >= USB_MAX_DEVICES)
        return 0;
    struct usb_device *d = &devices[device_count];
    memset(d, 0, sizeof *d);
    return d;
}

void usb_add_device(struct usb_device *d) {
    d->used = 1;
    device_count++;
    kprintf("[OK] USB device %d: %04x:%04x %s\n", device_count, d->vendor, d->product,
            d->product_name[0] ? d->product_name : "(no name)");
}

const struct usb_device *usb_get(int index) {
    return index >= 0 && index < device_count ? &devices[index] : 0;
}

void usb_string(const uint8_t *buf, int n, char *out, int size) {
    out[0] = 0;
    if (n < 2)
        return;
    int chars = (buf[0] - 2) / 2, k = 0;
    for (int i = 0; i < chars && k < size - 1 && 2 + i * 2 < n; i++) {
        uint8_t c = buf[2 + i * 2];
        out[k++] = c >= 32 && c < 127 ? (char)c : '?';
    }
    out[k] = 0;
}

int usb_parse_config(struct usb_device *d, const uint8_t *desc, int total) {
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
            d->int_maxp = (desc[off + 4] | desc[off + 5] << 8) & 0x7FF;
            d->int_interval = desc[off + 6];
        }
    }
    return total >= 9 ? desc[5] : 0;
}

int usb_hid_layout(const uint8_t *r, int len, struct hid_layout *out) {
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
                    } else if (page == 1 && usage == 0x38 && !out->wheel.size) {
                        out->wheel = (struct hid_field){ at, (int)size, logical_max };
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
    case 0x4A: return KEY_HOME;
    case 0x4B: return KEY_PGUP;
    case 0x4C: return KEY_DELETE;
    case 0x4D: return KEY_END;
    case 0x4E: return KEY_PGDN;
    case 0x4F: return KEY_RIGHT;
    case 0x50: return KEY_LEFT;
    case 0x51: return KEY_DOWN;
    case 0x52: return KEY_UP;
    }
    return 0;
}

static void keyboard_report(struct usb_hid *h, const uint8_t *r) {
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

static void tablet_report(struct usb_hid *h, const uint8_t *r, int len) {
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
    if (l->wheel.size && (l->wheel.offset + l->wheel.size + 7) / 8 <= len) {
        uint32_t raw = bits(r, l->wheel.offset, l->wheel.size);
        int32_t value = l->wheel.size < 32 && (raw & (1u << (l->wheel.size - 1))) ? (int32_t)(raw | ~((1u << l->wheel.size) - 1))
                                                                                  : (int32_t)raw;
        ev.wheel = (int8_t)(value > 0 ? 1 : value < 0 ? -1 : 0);
    }
    input_push(&ev);
}


void usb_hid_input(struct usb_hid *h, const uint8_t *buf, int len) {
    if (h->dev->hid == USB_HID_KEYBOARD && len >= 8)
        keyboard_report(h, buf);
    else if (h->dev->hid == USB_HID_MOUSE && len >= 3)
        mouse_report(buf);
    else if (h->dev->hid == USB_HID_TABLET)
        tablet_report(h, buf, len);
}

int usb_init(void) {
    int uhci = uhci_init();
    int xhci = xhci_init();
    return uhci == 0 || xhci == 0 ? 0 : -1;
}
