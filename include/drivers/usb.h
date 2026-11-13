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
};

int usb_init(void);
const struct usb_device *usb_get(int index);
