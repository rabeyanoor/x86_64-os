#pragma once

#include <stdint.h>

#define USB_MAX_DEVICES 8

enum { USB_HID_NONE, USB_HID_KEYBOARD, USB_HID_MOUSE, USB_HID_TABLET };

struct usb_device {
    int used;
    int addr, port, low_speed;
    int max_packet;
    uint16_t vendor, product;
    uint8_t cls, subclass, protocol;
    char product_name[32];
    char manufacturer[32];
    int hid;
    uint8_t iface;
    uint8_t int_ep;
    int int_maxp;
    int int_interval;
    int speed;
};

int usb_init(void);
const struct usb_device *usb_get(int index);

struct hid_field {
    int offset, size;
    int32_t max;
};

struct hid_layout {
    int report_id;
    struct hid_field buttons, x, y, wheel;
};

struct usb_hid {
    struct hid_layout layout;
    uint8_t last[8];
    struct usb_device *dev;
};

struct usb_device *usb_new_device(void);
void usb_add_device(struct usb_device *d);
void usb_string(const uint8_t *buf, int n, char *out, int size);
int usb_parse_config(struct usb_device *d, const uint8_t *desc, int total);
int usb_hid_layout(const uint8_t *r, int len, struct hid_layout *out);
void usb_hid_input(struct usb_hid *h, const uint8_t *buf, int len);
int uhci_init(void);
int xhci_init(void);
