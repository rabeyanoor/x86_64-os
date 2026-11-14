import re
from harness import Machine, check


def run():
    m = Machine()
    try:
        if not check("procfs: boot", m.boot()):
            return
        check("procfs: devfs and proc are mounted at boot", "devfs at /dev, proc at /proc" in m.log())
        out = m.output("ls /dev")
        check("devfs: /dev lists the devices",
              all(d in out for d in ["console", "tty", "null", "zero", "random"]), out)
        out = m.output("echo gone > /dev/null")
        check("devfs: writing to /dev/null works", "gone" not in out.split("\n", 1)[-1], out)
        out = m.output("touch /dev/newfile")
        check("devfs: files cannot be created in /dev", "cannot create" in out, out)
        out = m.output("ls /proc")
        check("procfs: /proc lists files and process directories",
              all(n in out for n in ["meminfo", "uptime", "version", "mounts", "self/", "1/"]), out)
        out = m.output("cat /proc/meminfo")
        check("procfs: /proc/meminfo shows memory", re.search(r"MemTotal: \d+ kB", out)
              and re.search(r"MemFree: \d+ kB", out), out)
        out = m.output("cat /proc/self/status")
        check("procfs: /proc/self/status describes the reading process",
              "Name: cat" in out and "State: R" in out and "Uid: 1000" in out, out)
        out = m.output("cat /proc/1/status")
        check("procfs: /proc/1/status describes init", "Name: init" in out and "PPid: 0" in out, out)
        out = m.output("cat /proc/mounts")
        check("procfs: /proc/mounts lists the mounts",
              "proc /proc proc" in out and "devfs /dev devfs" in out, out)
        out = m.output("cat /proc/version")
        check("procfs: /proc/version shows the kernel version", re.search(r"x86_64-os version \d+\.\d+\.\d+", out), out)
        out = m.output("grep initialized /proc/kmsg")
        check("procfs: /proc/kmsg holds the kernel log", "Kernel initialized" in out, out)
        out = m.output("cat /proc/999/status")
        check("procfs: a missing process has no directory", "no such file" in out, out)
        out = m.output("rm /proc/meminfo")
        check("procfs: /proc files cannot be removed", "meminfo" in m.output("ls /proc"), out)
        out = m.output("futextest", 120)
        for name in ["wait returns EAGAIN when the value differs", "wait with a timeout returns ETIMEDOUT",
                     "wake with no waiters wakes nobody", "wake releases a waiting thread",
                     "a futex lock keeps a counter exact across 4 threads",
                     "wake works across processes on shared memory"]:
            check("futex: " + name, re.search(r"PASS  futex: " + re.escape(name), out), out)
    finally:
        m.stop()
