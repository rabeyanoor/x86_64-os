import re
from harness import Machine, check


def run():
    m = Machine()
    try:
        booted = m.boot()
        log = m.log()
        check("boot: reaches the minios> prompt", booted, log[-400:])
        check("boot: banner shows MiniOS, Limine and x86_64",
              "MiniOS" in log and "Bootloader: Limine" in log and "Architecture: x86_64" in log
              and re.search(r"Kernel: MiniOS \d+\.\d+\.\d+", log) is not None)
        for marker in ["[OK] GDT and TSS loaded", "[OK] IDT with 256 vectors", "[OK] Interrupt system ready",
                       "[OK] Memory detected", "[OK] Paging", "[OK] Kernel code and read-only data are write-protected", "[OK] Heap self-test", "[OK] Timer initialized",
                       "[OK] CPU:", "[OK] Scheduler", "[OK] PCI", "[OK] System calls", "[OK] Filesystem",
                       "[OK] Desktop", "[OK] Kernel initialized", "Welcome to MiniOS!"]:
            check("boot: " + marker, marker in log)
        if not booted:
            return
        out = m.output("echo Hello MiniOS")
        check("keyboard to terminal: typed text reaches the shell", "Hello MiniOS" in out, out)
        out = m.output("help")
        check("help lists the spec commands", all(c in out for c in
              ["help", "clear", "echo", "pwd", "ls", "cd", "mkdir", "touch", "cat", "write", "rm",
               "sysinfo", "meminfo", "ps", "kill", "top", "uptime", "reboot", "shutdown", "schedinfo", "mount"]), out)
        out = m.output("sysinfo")
        check("sysinfo shows OS name, architecture, version, boot mode, CPU and memory",
              all(k in out for k in ["OS Name: MiniOS", "Architecture: x86_64", "Kernel Version:",
                                    "Boot Mode:", "CPU:", "Memory:"]), out)
        out = m.output("ps")
        check("process to scheduler: ps shows init and the shell",
              re.search(r"1\s+0\s+1\s+1\s+init", out) is not None and "shell" in out, out)
        out = m.output("whoami")
        check("the shell runs as a normal user", "user (uid 1000)" in out, out)
        out = m.output("uptime")
        check("uptime prints the running time", re.search(r"\d+:\d\d:\d\d|\d+ s", out) is not None, out)
        out = m.output("nosuchcommand")
        check("unknown command is reported", "command not found" in out, out)
    finally:
        m.stop()

    m = Machine()
    try:
        m.boot()
        m.key("f1")
        found = m.wait_for(r"CPU EXCEPTION 14: Page Fault", 10)
        m.wait_for(r"MiniOS stopped safely", 5)
        log = m.log()
        check("kernel page fault shows the exception screen with registers",
              found is not None and "RIP=" in log, log[-300:])
        check("kernel panic output matches the spec: CR2, error code, [KERNEL PANIC]",
              all(k in log for k in ["[ERROR] Page fault detected", "CR2: 0x", "Error Code: 0x",
                                     "[KERNEL PANIC]", "MiniOS stopped safely."]), log[-500:])
    finally:
        m.stop()
