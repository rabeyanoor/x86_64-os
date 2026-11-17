from harness import Machine, check
import harness

XHCI = ["-machine", "i8042=off", "-device", "qemu-xhci,id=xhci",
        "-device", "usb-kbd,bus=xhci.0", "-device", "usb-tablet,bus=xhci.0"]


def run():
    saved = list(harness.EXTRA)
    harness.EXTRA[:] = saved + XHCI
    m = Machine(qmp=True)
    try:
        ok = m.boot()
        log = m.log()
        check("xhci: boots with only USB 3 input", ok and "No PS/2 controller" in log, log[-600:])
        check("xhci: the controller finds the keyboard and the tablet",
              "QEMU USB Keyboard" in log and "QEMU USB Tablet" in log and "xHCI controller, 8 ports, 2 devices" in log,
              log[-600:])
        out = m.output("echo typed on a usb three keyboard")
        check("xhci: typing works through the xHCI keyboard", "typed on a usb three keyboard" in out, out)
        out = m.output("lsusb")
        check("xhci: lsusb lists both devices", "HID keyboard" in out and "HID pointer (tablet)" in out, out)
        m.point_at(64, 44 + 3 * 84 + 22)
        m.double_click()
        check("xhci: the tablet places the pointer and double-clicks an icon",
              m.wait_for(r"wm: show Calculator", 10), m.log()[-300:])
    finally:
        m.stop()
        harness.EXTRA[:] = saved
    harness.EXTRA[:] = saved + ["-device", "qemu-xhci,id=xhci", "-device", "ich9-usb-uhci1,id=uhci",
                                "-device", "usb-kbd,bus=uhci.0,port=1", "-device", "usb-tablet,bus=xhci.0"]
    m = Machine()
    try:
        ok = m.boot()
        log = m.log()
        check("xhci: UHCI and xHCI work side by side",
              ok and "UHCI controller, 1 device" in log and "xHCI controller, 8 ports, 1 device" in log, log[-600:])
    finally:
        m.stop()
        harness.EXTRA[:] = saved
