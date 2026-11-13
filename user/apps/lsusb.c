#include <libc.h>

static const char *class_name(int cls, int sub, int proto) {
    if (cls == 3 && sub == 1 && proto == 1)
        return "HID keyboard";
    if (cls == 3 && sub == 1 && proto == 2)
        return "HID mouse";
    if (cls == 3 && sub == 0 && proto == 0)
        return "HID pointer (tablet)";
    if (cls == 3)
        return "HID device";
    if (cls == 8)
        return "mass storage";
    if (cls == 9)
        return "hub";
    return "device";
}

int main(void) {
    struct usb_info u;
    int n = 0;
    for (int i = 0; usbinfo(i, &u) == 1; i++, n++)
        printf("Bus 001 Device %03d: ID %04x:%04x %s %s (%s, %s speed, port %d)\n", u.addr, u.vendor, u.product,
               u.maker, u.name, class_name(u.cls, u.subclass, u.protocol), u.low_speed ? "low" : "full", u.port);
    if (!n)
        puts("lsusb: no USB devices (start QEMU with a UHCI controller and a USB device)");
    return 0;
}
