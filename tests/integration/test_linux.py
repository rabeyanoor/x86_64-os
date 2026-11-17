import os
import re
import shutil
import subprocess
import tempfile
from harness import Machine, check, make_disk

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, "..", "linux", "linuxhello.c")


def build(work):
    zig = shutil.which("zig")
    if not zig:
        return None
    out = os.path.join(work, "linuxhello")
    r = subprocess.run([zig, "cc", "-target", "x86_64-linux-musl", "-static", "-O2", "-o", out, SOURCE],
                       capture_output=True, text=True)
    return out if r.returncode == 0 else None


def run():
    work = tempfile.mkdtemp(prefix="x86_64-os-linux-")
    binary = build(work)
    if not binary:
        print("SKIP  linux tests (zig is needed to build a Linux test program)")
        return
    disk = os.path.join(work, "disk.img")
    if not make_disk(disk):
        print("SKIP  linux tests (mkfs.fat not found)")
        return
    subprocess.run(["mcopy", "-i", disk, binary, "::linuxhello"], check=True)
    m = Machine(disk=disk)
    try:
        if not check("linux: boot with a disk holding a Linux program", m.boot()):
            return
        out = m.output("/disk/linuxhello one two", 60)
        check("linux: a static musl program starts and prints", "linux hello from a musl binary" in out, out)
        check("linux: it receives its arguments", "args: /disk/linuxhello one two" in out, out)
        check("linux: uname answers", "uname: x86_64-os 6.1.0-x86_64-os x86_64" in out, out)
        check("linux: malloc works (brk and mmap)", "malloc: 1792" in out, out)
        check("linux: files are written and read back", "file: written by linux code 42" in out, out)
        check("linux: stat reports the size", "stat: 25 bytes" in out, out)
        check("linux: getcwd works", re.search(r"cwd: /\S*", out), out)
        check("linux: clock_gettime works", "clock: 1" in out, out)
        check("linux: errno comes back as ENOENT", "missing: ENOENT" in out, out)
        check("linux: fork and waitpid work", "child says hi" in out and "child exit: 7" in out, out)
        check("linux: the environment has HOME", re.search(r"env HOME=/\S*", out), out)
        check("linux: the exit code reaches the shell", "[exit 3]" in out, out)
        out = m.output("cat /tmp/linux.txt")
        check("linux: native programs read what the Linux program wrote", "written by linux code 42" in out, out)
        out = m.output("echo native still works")
        check("linux: native programs still run", "native still works" in out, out)
        check("linux: no system call was missing", "[linux]" not in m.log(), m.log()[-600:])
    finally:
        m.stop()
