import re
from harness import Machine, check


def run():
    m = Machine()
    try:
        ok = m.boot_entry(5)
        log = m.log()
        check("boot menu: text mode entry boots to the shell", ok, log[-300:])
        check("boot menu: text mode passes gui=off and skips the desktop",
              "Boot options: gui=off" in log and "[OK] Text mode" in log and "[OK] Desktop" not in log, log[-600:])
        out = m.output("echo typed in text mode")
        check("boot menu: keyboard works in text mode", "typed in text mode" in out, out)
    finally:
        m.stop()
    m = Machine()
    try:
        ok = m.boot_entry(6)
        log = m.log()
        check("boot menu: MLFQ entry applies the scheduler option",
              ok and "[OK] Scheduler from boot options: MLFQ, 20 ms quantum" in log, log[-600:])
        out = m.output("sysinfo")
        check("boot menu: sysinfo shows the boot options", "Boot Options: sched=mlfq quantum=20" in out, out)
    finally:
        m.stop()
    m = Machine(network=True)
    try:
        ok = m.boot_entry(2)
        log = m.log()
        check("boot menu: safe mode starts without disk and network drivers",
              ok and "Boot options: disk=off net=off" in log and "[OK] Network" not in log, log[-600:])
    finally:
        m.stop()
    m = Machine()
    try:
        ok = m.boot_entry(3)
        check("boot menu: Recovery Tools opens the Recovery app",
              ok and "Boot options: recovery=on" in m.log() and "wm: show Recovery" in m.log(), m.log()[-600:])
    finally:
        m.stop()
    m = Machine()
    try:
        ok = m.boot_entry(4)
        log = m.log()
        check("boot menu: Memory Test checks free memory before the system starts",
              ok and re.search(r"\[OK\] Memory test: \d+ MB tested, 0 errors", log), log[-600:])
    finally:
        m.stop()
    m = Machine()
    try:
        ok = m.boot_entry(1)
        check("boot menu: Install x86_64-os opens the installer",
              ok and "Boot options: install=on" in m.log() and "wm: show Install x86_64-os" in m.log(), m.log()[-600:])
    finally:
        m.stop()
