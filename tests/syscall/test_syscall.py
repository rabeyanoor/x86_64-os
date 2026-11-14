import re
import time
import harness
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
        out = m.output("fdtest", 60)
        for name in ["pipe passes data and reports end of file", "pipe between processes moves 100 KB",
                     "writing to a pipe with no reader gives EPIPE", "dup shares the file position",
                     "dup2 redirects standard output", "dup2 rejects a bad descriptor",
                     "lseek moves within a file (SET, CUR, END)", "lseek on a pipe gives ESPIPE",
                     "pipe fails cleanly when the descriptor table is full"]:
            check("fd: " + name, re.search(r"PASS  " + re.escape(name), out), out)
        out = m.output("sigtest", 90)
        for name in ["a handler runs for a signal sent to itself", "a blocked signal waits until it is unblocked",
                     "a signal is blocked while its handler runs", "registers and FPU state survive a handler",
                     "a signal interrupts a busy loop and the loop goes on", "SIGTERM ends a program by default",
                     "SIG_IGN ignores SIGTERM and SIGKILL still ends it", "a SIGSEGV handler catches a bad pointer",
                     "a signal wakes a sleeping program with EINTR", "SIGCHLD arrives when a child exits",
                     "writing to a closed pipe ends the writer with SIGPIPE", "SIGKILL cannot be caught",
                     "kill with signal 0 checks that a process exists"]:
            check("signal: " + name, re.search(r"PASS  " + re.escape(name), out), out)
        out = m.output("polltest", 60)
        for name in ["an empty pipe is writable but not readable", "a pipe with data is readable",
                     "poll waits for its timeout when nothing happens", "poll wakes up when data arrives",
                     "a pipe whose writer closed reports POLLHUP", "a closed descriptor reports POLLNVAL",
                     "a signal interrupts poll with EINTR", "socket() returns a file descriptor",
                     "writing to an unconnected socket gives ENOTCONN",
                     "a listening socket with no client is not readable",
                     "a socket descriptor can be duplicated and closed", "socket calls on a pipe give ENOTSOCK"]:
            check("poll: " + name, re.search(r"PASS  " + re.escape(name), out), out)
        out = m.output("jobtest", 60)
        for name in ["a program knows its process group and session", "the foreground job owns the terminal",
                     "setpgid puts a child in a group of its own", "SIGSTOP stops a program and waitpid reports it",
                     "SIGCONT continues it and waitpid reports that", "a stopped program can still be terminated",
                     "a second child joins the first one's group", "kill with a negative pid signals the whole group",
                     "waitpid on a group sees every member stop", "a program can catch SIGTSTP",
                     "setsid makes a new session and a leader cannot do it twice",
                     "setpgid cannot move a process into another session's group",
                     "a background read from the terminal stops with SIGTTIN",
                     "with SIGTTIN ignored a background read fails with EIO"]:
            check("jobs: " + name, re.search(r"PASS  " + re.escape(name), out), out)
        m.type("sleep 60\n")
        time.sleep(1.5)
        m.monitor("sendkey ctrl-z", 0.3)
        check("jobs: Ctrl+Z stops the foreground job", m.wait_for(r"\[\d+\] stopped  sleep 60", 10), m.log()[-300:])
        m.wait_for(harness.PROMPT, 10)
        out = m.output("jobs")
        check("jobs: jobs lists the stopped job", re.search(r"\[\d+\] stopped\s+\d+\s+sleep 60", out), out)
        out = m.output("ps")
        check("jobs: ps shows the job as STOPPED", re.search(r"sleep\s+STOPPED", out), out)
        out = m.output("bg")
        check("jobs: bg continues the job in the background", re.search(r"\[\d+\] sleep 60 &", out), out)
        out = m.output("jobs")
        check("jobs: the job is running again", re.search(r"\[\d+\] running\s+\d+\s+sleep 60", out), out)
        m.type("fg\n")
        time.sleep(1.5)
        m.monitor("sendkey ctrl-c", 0.3)
        check("jobs: fg brings the job back and Ctrl+C ends it", m.wait_for(r"\[interrupted\]", 10), m.log()[-300:])
        m.wait_for(harness.PROMPT, 10)
        m.type("cat | wc\n")
        time.sleep(1.5)
        m.monitor("sendkey ctrl-c", 0.3)
        check("jobs: Ctrl+C ends every program of a pipeline", m.wait_for(r"\[interrupted\]", 10), m.log()[-300:])
        m.wait_for(harness.PROMPT, 10)
        out = m.output("jobs")
        out = m.output("echo jobs clean")
        check("jobs: no job is left behind", "jobs clean" in out and "stopped" not in out, out)
        m.output("echo hello world > /tmp/sh.txt")
        m.output("echo second line >> /tmp/sh.txt")
        out = m.output("cat /tmp/sh.txt")
        check("shell: > writes and >> appends", re.search(r"hello world\s+second line", out), out)
        out = m.output("wc < /tmp/sh.txt")
        check("shell: < reads a file as input", re.search(r"\b2\s+4\s+24\b", out), out)
        out = m.output("ls /bin | grep test | wc -l")
        n = re.search(r"^\s*(\d+)\s*$", out, re.M)
        check("shell: a three-stage pipeline gives the right count", n and int(n.group(1)) >= 5, out)
        out = m.output("cat /tmp/sh.txt | grep -n second")
        check("shell: grep finds a line in piped text", "2:second line" in out, out)
        out = m.output("help | grep -c Pipes")
        check("shell: built-in commands work in a pipeline", re.search(r"^1\s*$", out, re.M), out)
        out = m.output("nosuch | wc")
        check("shell: a missing program in a pipeline is reported", "nosuch: command not found" in out, out)
        out = m.output("ls |")
        check("shell: a pipe with no command is a syntax error", "syntax error" in out, out)
        m.output("rm /tmp/sh.txt")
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
            check("tty: kill stops a process waiting for keyboard input",
                  "shell" in out and re.search(r"\bcat\b", out) is None, out)
        out = m.output("cat /dev/console &")
        cp = re.search(r"\[(\d+)\] running", out)
        out = m.output("echo the shell still reads the keyboard")
        check("tty: a background program cannot take the shell's input",
              "the shell still reads the keyboard" in out.split("\n", 1)[-1], out)
        if cp:
            m.output("kill " + cp.group(1))
            m.output("echo reap")
        m.type("sleep 60\n")
        time.sleep(1.5)
        m.monitor("sendkey ctrl-c", 0.3)
        check("tty: Ctrl+C interrupts the foreground program", m.wait_for(r"\[interrupted\]", 10), m.log()[-300:])
        m.wait_for(harness.PROMPT, 10)
        out = m.output("echo after ctrl-c")
        check("tty: the shell keeps working after Ctrl+C", "after ctrl-c" in out, out)
        out = m.output("exit")
        check("syscall: init restarts the shell after exit (fork + execve)", "starting a new one" in out or "@x86_64-os:" in out, out)
        out = m.output("whoami")
        check("syscall: the new shell runs as user again", "rabeya100x (uid 1000)" in out, out)
    finally:
        m.stop()
