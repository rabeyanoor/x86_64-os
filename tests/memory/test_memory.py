import re
from harness import Machine, check


def run():
    m = Machine()
    try:
        if not check("memory: boot", m.boot()):
            return
        log = m.log()
        check("memory: kernel heap self-test passes at boot", "[OK] Heap self-test" in log)
        check("memory: physical memory is detected", re.search(r"\[OK\] Memory detected: \d+ MB free", log))
        out = m.output("memtest", 120)
        for name in ["allocate and free 1000 blocks", "no memory leak after 30 processes",
                     "pages are allocated on first touch", "invalid access to address 0",
                     "user write to kernel memory", "access past the heap end",
                     "huge allocation fails cleanly", "sbrk refuses a 1 TB request",
                     "fork shares pages instead of copying them (copy-on-write)",
                     "a write after fork copies only that page, the parent keeps its data"]:
            check("memory: " + name, re.search(r"PASS  " + re.escape(name), out), out)
        out = m.output("mmtest", 120)
        for name in ["anonymous memory is zeroed and writable", "a private mapping is copied on fork",
                     "a shared mapping is shared with a child", "munmap of the middle page keeps the others",
                     "an unmapped page faults", "mprotect read-only stops writes",
                     "read() into a read-only mapping gives EFAULT", "PROT_NONE stops reads",
                     "mprotect can give write access back", "code in a mapping without PROT_EXEC does not run",
                     "code runs after mprotect PROT_EXEC", "MAP_FIXED maps at the given address",
                     "a 64 MB mapping uses memory only for touched pages", "mmap of a file is refused with ENODEV",
                     "mmap of zero bytes is refused", "munmap of an unaligned address is refused",
                     "mprotect on memory that is not mapped is refused"]:
            check("mmap: " + name, re.search(r"PASS  " + re.escape(name), out), out)
        out = m.output("stress 50", 120)
        leak = re.search(r"free (\d+) KB -> (\d+) KB", out)
        check("memory: 50 processes do not leak physical memory",
              leak is not None and leak.group(1) == leak.group(2), out)
        out = m.output("meminfo")
        check("memory: meminfo prints the spec fields",
              all(k in out for k in ["Total RAM:", "Kernel Memory:", "Free Memory:", "Used Memory:",
                                    "Paging: Enabled", "Virtual Memory: Active", "Heap Allocator: Ready"]), out)
        out = m.output("crash")
        check("memory: a page fault kills only the faulting process", "process killed" in out, out)
        out = m.output("echo still alive")
        check("memory: the system keeps running after the fault", "still alive" in out, out)
    finally:
        m.stop()
