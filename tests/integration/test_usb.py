from harness import Machine, check, EXTRA
import harness

USB = ["-machine", "i8042=off", "-device", "ich9-usb-uhci1,id=uhci",
       "-device", "usb-kbd,bus=uhci.0,port=1", "-device", "usb-mouse,bus=uhci.0,port=2"]
TABLET = ["-device", "ich9-usb-uhci1,id=uhci", "-device", "usb-kbd,bus=uhci.0,port=1",
          "-device", "usb-tablet,bus=uhci.0,port=2"]


def run():
    saved = list(harness.EXTRA)
    harness.EXTRA[:] = saved + USB
    m = Machine()
    try:
        ok = m.boot()
        log = m.log()
        check("usb: boots without a PS/2 controller", ok and "No PS/2 controller" in log, log[-500:])
        check("usb: UHCI finds the keyboard and the mouse",
              "USB Keyboard" in log and "USB Mouse" in log and "UHCI controller, 2 devices" in log, log[-500:])
        out = m.output("echo typed on a usb keyboard")
        check("usb: typing works through the USB keyboard", "typed on a usb keyboard" in out, out)
        out = m.output("lsusb")
        check("usb: lsusb lists the devices with IDs and classes",
              "ID 0627:0001" in out and "HID keyboard" in out and "HID mouse" in out, out)
        m.move_to(64, 44 + 3 * 84 + 22)
        m.double_click()
        check("usb: the USB mouse moves the pointer and double-clicks an icon",
              m.wait_for(r"wm: show Calculator", 10), m.log()[-300:])
    finally:
        m.stop()
    harness.EXTRA[:] = saved + TABLET
    m = Machine(qmp=True)
    try:
        ok = m.boot()
        log = m.log()
        check("usb: a USB tablet is found by reading its HID report descriptor",
              ok and "QEMU USB Tablet" in log and "UHCI controller, 2 devices" in log, log[-500:])
        out = m.output("lsusb")
        check("usb: lsusb shows the tablet as a pointer", "HID pointer (tablet)" in out, out)
        m.point_at(64, 44 + 3 * 84 + 22)
        m.double_click()
        check("usb: the tablet places the pointer exactly and double-clicks an icon",
              m.wait_for(r"wm: show Calculator", 10), m.log()[-300:])
    finally:
        m.stop()
        harness.EXTRA[:] = saved
