import re
import time
from harness import Machine, check


def run():
    m = Machine()
    try:
        if not check("syscall: boot", m.boot()):
            return
        out = m.output("sectest", 60)
        for name in ["cli in user mode is blocked", "hlt in user mode is blocked", "port I/O in user mode is blocked",
                     "reading CR3 in user mode is blocked", "reading kernel memory is blocked",
                     "writing to the program's own code is blocked", "running code from the stack is blocked",
                     "stack smashing is detected", "invalid system call number returns ENOSYS",
                     "kernel pointer passed to write() is rejected", "unmapped pointer passed to read() is rejected",
                     "read() into read-only code is rejected", "bad path pointer in open() is rejected",
                     "user cannot write /etc/config", "user cannot delete /bin/ls", "user cannot kill init",
                     "user cannot become root", "user cannot raise its own priority",
                     "ELF with a program header offset that overflows is refused",
                     "ELF with a segment offset that overflows is refused",
                     "ELF that maps kernel addresses is refused", "ELF that maps page 0 is refused",
                     "ELF with an entry point in the kernel is refused"]:
            check("security: " + name, re.search(r"PASS  " + re.escape(name), out), out)
        out = m.output("hello a b")
        check("syscall: exec passes argv and malloc works", "argv[2] = b" in out and "malloc works" in out, out)
        out = m.output("forktest")
        check("syscall: fork copies memory and wait returns exit codes", "forktest: ok" in out, out)
        m.output("fpu 2 &")
        out = m.output("fpu 5", 60)
        m.wait_for(r"fpu 2: .*: \w+", 60)
        log = m.log()
        check("syscall: FPU state is kept per process",
              "CORRUPTED" not in log and re.search(r"fpu 2: .*: ok", log) and re.search(r"fpu 5: .*: ok", log), out)
        out = m.output("sleep 60 &")
        pid = re.search(r"\[(\d+)\] running", out)
        out = m.output("ps")
        check("syscall: background job shows in ps", "sleep" in out, out)
        if pid:
            out = m.output("kill " + pid.group(1))
            check("syscall: kill terminates the process", "terminated" in out, out)
            out = m.output("echo after kill")
            out = m.output("ps")
            check("syscall: the killed process is reaped", "sleep" not in out, out)
        out = m.output("threads", 60)
        check("threads: user threads share memory and a mutex keeps the counter exact",
              "counter 80000 (expected 80000)" in out and "threads: ok" in out, out)
        out = m.output("deadlock", 30)
        check("sync: a lock-order deadlock is detected and both threads finish",
              "detected and avoided" in out and "is refused" in out, out)
        out = m.output("threads crash", 30)
        check("threads: a fault in one thread ends the whole process", "[exit -142]" in out, out)
        out = m.output("threads spin &")
        tp = re.search(r"\[(\d+)\] running", out)
        if tp:
            m.output("kill " + tp.group(1))
            m.output("sleep 1")
            m.output("echo reaped")
            out = m.output("ps")
            running = re.search(r"threads\s+(READY|RUNNING|BLOCKED|NEW)", out)
            check("threads: kill stops a process with running threads", running is None, out)
        out = m.output("cat /dev/console &")
        cp = re.search(r"\[(\d+)\] running", out)
        if cp:
            m.output("kill " + cp.group(1))
            m.output("echo reap")
            out = m.output("ps")
            check("tty: kill stops a process waiting for keyboard input", re.search(r"\bcat\b", out) is None, out)
        m.type("sleep 60\n")
        time.sleep(1.5)
        m.monitor("sendkey ctrl-c", 0.3)
        check("tty: Ctrl+C interrupts the foreground program", m.wait_for(r"\[interrupted\]", 10), m.log()[-300:])
        m.wait_for(r"minios> ", 10)
        out = m.output("echo after ctrl-c")
        check("tty: the shell keeps working after Ctrl+C", "after ctrl-c" in out, out)
        out = m.output("exit")
        check("syscall: init restarts the shell after exit (fork + execve)", "starting a new one" in out or "minios>" in out, out)
        out = m.output("whoami")
        check("syscall: the new shell runs as user again", "user (uid 1000)" in out, out)
    finally:
        m.stop()
