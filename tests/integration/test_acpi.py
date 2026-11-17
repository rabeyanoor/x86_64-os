import re
import time
from harness import Machine, check


def run():
    for cpus in (1, 4):
        m = Machine(smp=cpus)
        try:
            if not check("acpi: boot with %d CPU%s" % (cpus, "s" if cpus > 1 else ""), m.boot()):
                continue
            found = re.search(r"\[OK\] ACPI (\d)\.0 \((\w+)\s*\): (\d+) CPUs?, power off via S5, reset via (\w+)", m.log())
            check("acpi: the tables are found and S5 is parsed (%d CPU)" % cpus, found, m.log()[-800:])
            check("acpi: the MADT reports %d CPU%s" % (cpus, "s" if cpus > 1 else ""),
                  found and int(found.group(3)) == cpus, found.group(0) if found else "")
            if cpus == 1:
                m.type("shutdown\n")
                end = time.time() + 20
                while time.time() < end and m.proc.poll() is None:
                    time.sleep(0.2)
                check("acpi: shutdown turns the machine off", m.proc.poll() is not None, m.log()[-300:])
        finally:
            m.stop()
