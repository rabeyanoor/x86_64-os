#!/usr/bin/env python3
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "x86_64-os.iso")
QEMU = os.environ.get("QEMU", "qemu-system-x86_64")
EXTRA = os.environ.get("QEMU_EXTRA", "").split()

KEYS = {'"': 'shift-apostrophe', '&': 'shift-7', '+': 'shift-equal', '*': 'shift-8',
        ' ': 'spc', '\n': 'ret', '/': 'slash', '-': 'minus', '.': 'dot',
        '_': 'shift-minus', ',': 'comma', '=': 'equal', ':': 'shift-semicolon'}


def make_disk(path):
    if not shutil.which("mkfs.fat"):
        return False
    with open(path, "wb") as f:
        f.truncate(64 * 1024 * 1024)
    return subprocess.run(["mkfs.fat", "-F", "32", "-n", "X86OS", path],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


class Machine:
    def __init__(self, disk=None):
        self.dir = tempfile.mkdtemp(prefix="x86_64-os-test-")
        self.serial = os.path.join(self.dir, "serial.log")
        self.sock = os.path.join(self.dir, "monitor.sock")
        drive = []
        if disk:
            drive = ["-drive", "file=%s,if=none,format=raw,id=disk0" % disk,
                     "-device", "virtio-blk-pci,drive=disk0"]
        self.proc = subprocess.Popen(
            [QEMU, "-M", "q35", "-m", "512M", "-nic", "none", "-display", "none",
             "-cdrom", ISO, "-boot", "d", "-no-reboot",
             "-serial", "file:" + self.serial,
             "-monitor", "unix:" + self.sock + ",server,nowait"] + drive + EXTRA,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.mark = 0

    def log(self):
        try:
            with open(self.serial, "rb") as f:
                return f.read().decode("utf-8", "replace")
        except FileNotFoundError:
            return ""

    def wait_for(self, pattern, timeout=20):
        end = time.time() + timeout
        while time.time() < end:
            text = self.log()
            m = re.search(pattern, text[self.mark:])
            if m:
                self.mark += m.end()
                return m
            if self.proc.poll() is not None:
                break
            time.sleep(0.1)
        return None

    def monitor(self, command):
        s = socket.socket(socket.AF_UNIX)
        for _ in range(50):
            try:
                s.connect(self.sock)
                break
            except OSError:
                time.sleep(0.1)
        s.sendall((command + "\n").encode())
        time.sleep(0.05)
        s.close()

    def type(self, text):
        for ch in text:
            if ch in KEYS:
                key = KEYS[ch]
            elif ch.isupper():
                key = "shift-" + ch.lower()
            else:
                key = ch
            self.monitor("sendkey " + key)
            time.sleep(0.02)

    def run(self, command, timeout=20):
        self.type(command + "\n")
        m = self.wait_for(r"x86_64-os:[^>\n]*> ", timeout)
        return self.log()[: self.mark] if m else None

    def output(self, command, timeout=20):
        start = self.mark
        text = self.run(command, timeout)
        return "" if text is None else text[start:]

    def stop(self):
        self.proc.kill()
        self.proc.wait()


results = []


def check(name, ok, detail=""):
    results.append((name, ok))
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "   " + detail))


def shell_tests():
    m = Machine()
    try:
        booted = m.wait_for(r"x86_64-os:/home/user> ", 60)
        log = m.log()
        check("boot reaches the shell", booted is not None, log[-300:])
        for marker in ["[OK] GDT and TSS loaded", "[OK] Memory detected", "[OK] Paging",
                       "[OK] FPU and SSE enabled", "[OK] PCI",
                       "[OK] Heap self-test", "[OK] Timer initialized", "[OK] Scheduler",
                       "[OK] Filesystem", "[OK] System calls"]:
            check("boot: " + marker, marker in log)
        if not booted:
            return

        out = m.output("echo Hello MiniOS")
        check("echo prints its arguments", "Hello MiniOS" in out, out)

        out = m.output("ls /bin")
        check("ls lists /bin", all(p in out for p in ["sh", "ls", "cat", "ps"]), out)

        m.output("mkdir projects")
        m.output("cd projects")
        out = m.output("pwd")
        check("mkdir, cd and pwd", "/home/user/projects" in out, out)

        m.output('write hello.txt "Hello MiniOS"')
        out = m.output("cat hello.txt")
        check("write then cat returns the text", "Hello MiniOS" in out, out)

        m.output("write -a hello.txt second line")
        out = m.output("cat hello.txt")
        check("write -a appends", "Hello MiniOS\nsecond line" in out.replace("\r", ""), out)

        out = m.output("ls")
        check("file size is listed", re.search(r"hello\.txt\s+25 bytes", out) is not None, out)

        m.output("cd ..")
        out = m.output("rm projects")
        check("rm refuses a non-empty directory", "cannot remove" in out, out)
        m.output("rm projects/hello.txt")
        m.output("rm projects")
        out = m.output("ls")
        check("rm deletes file and directory", "projects" not in out, out)

        out = m.output("cat /nope.txt")
        check("missing file is reported", "no such file" in out, out)
        out = m.output("cd /nope")
        check("missing directory is reported", "no such directory" in out, out)
        out = m.output("nosuchcommand")
        check("unknown command is reported", "command not found" in out, out)

        out = m.output("sleep 60 &")
        pid = re.search(r"\[(\d+)\] running", out)
        out = m.output("ps")
        check("ps shows the shell and the background job",
              re.search(r"\bsh\b", out) is not None and "sleep" in out, out)
        if pid:
            out = m.output("kill " + pid.group(1))
            check("kill terminates a process", "terminated" in out, out)
            out = m.output("ps")
            check("killed process is gone from ps", "sleep" not in out, out)

        out = m.output("hello a b")
        check("argv is passed to programs", "argv[2] = b" in out and "malloc works" in out, out)

        out = m.output("crash")
        check("user page fault kills only the process", "process killed" in out, out)
        out = m.output("echo still alive")
        check("system keeps running after a crash", "still alive" in out, out)

        out = m.output("stress 100", 60)
        leak = re.search(r"free (\d+) KB -> (\d+) KB", out)
        check("100 processes run without leaking memory",
              leak is not None and leak.group(1) == leak.group(2), out)

        out = m.output("meminfo")
        check("meminfo reports memory", "Total RAM" in out and "Free memory" in out, out)
        out = m.output("sysinfo")
        check("sysinfo reports the kernel version", "Kernel Version:" in out, out)
        out = m.output("schedinfo")
        check("schedinfo reports context switches",
              re.search(r"Context switches: +[1-9]", out) is not None, out)

        before = m.output("meminfo")
        out = m.output("forktest")
        check("fork copies the address space and wait returns the exit code",
              "forktest: ok" in out, out)
        m.output("forktest")
        after = m.output("meminfo")
        free = lambda t: re.search(r"Free memory: +(\d+)", t)
        check("fork does not leak memory",
              free(before) is not None and free(after) is not None
              and free(before).group(1) == free(after).group(1), before + after)

        out = m.output("fpu 2 & ", 60)
        out = m.output("fpu 5", 60)
        m.wait_for(r"fpu 2: .*: \w+", 60)
        log = m.log()
        check("two processes keep separate FPU state",
              "fpu 5:" in out and "fpu 5" in log and "CORRUPTED" not in log
              and re.search(r"fpu 2: .*: ok", log) is not None, out)
    finally:
        m.stop()


def disk_tests():
    folder = tempfile.mkdtemp(prefix="x86_64-os-disk-")
    disk = os.path.join(folder, "disk.img")
    if not make_disk(disk):
        print("SKIP  disk tests (mkfs.fat not found)")
        return
    m = Machine(disk)
    try:
        if not m.wait_for(r"x86_64-os:/home/user> ", 60):
            check("boot with a disk", False, m.log()[-300:])
            return
        log = m.log()
        check("virtio disk is detected", "[OK] Disk: virtio-blk, 64 MB" in log, log[-500:])
        check("FAT32 volume is mounted", "[OK] FAT32 volume mounted at /disk" in log, log[-500:])
        m.output("mkdir /disk/docs")
        m.output('write /disk/docs/note.txt "saved on disk"')
        m.output("cp /bin/hello /disk/hello")
        m.output("touch /disk/gone.txt")
        m.output("rm /disk/gone.txt")
        out = m.output("write /disk/Upper.txt x")
        check("names that do not fit 8.3 lowercase are refused", "cannot open" in out, out)
        out = m.output("df")
        check("df shows the disk", re.search(r"/disk +fat32 +\d+", out) is not None, out)
    finally:
        m.stop()

    m = Machine(disk)
    try:
        if not m.wait_for(r"x86_64-os:/home/user> ", 60):
            check("second boot with the disk", False, m.log()[-300:])
            return
        out = m.output("cat /disk/docs/note.txt")
        check("file survives a reboot", "saved on disk" in out, out)
        out = m.output("/disk/hello from disk")
        check("program copied to disk runs after a reboot", "argv[2] = disk" in out, out)
        out = m.output("ls /disk")
        check("deleted file stays deleted", "gone.txt" not in out and "docs/" in out, out)
    finally:
        m.stop()

    if shutil.which("fsck.fat"):
        r = subprocess.run(["fsck.fat", "-n", disk], capture_output=True, text=True)
        check("fsck.fat finds no errors on the disk image", r.returncode == 0, r.stdout + r.stderr)
    shutil.rmtree(folder, ignore_errors=True)


def exception_test():
    m = Machine()
    try:
        if not m.wait_for(r"x86_64-os:/home/user> ", 60):
            check("kernel exception screen", False, "no shell")
            return
        m.monitor("sendkey f1")
        found = m.wait_for(r"CPU EXCEPTION 14: Page Fault", 10)
        check("kernel page fault shows the exception screen", found is not None, m.log()[-300:])
    finally:
        m.stop()


def main():
    if not os.path.exists(ISO):
        print("x86_64-os.iso not found; run make first")
        return 2
    shell_tests()
    disk_tests()
    exception_test()
    passed = sum(1 for _, ok in results if ok)
    print("\n%d/%d tests passed" % (passed, len(results)))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
