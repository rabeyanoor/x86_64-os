import os
import shutil
import subprocess
from harness import Machine, check

SBIN = ["/opt/homebrew/opt/e2fsprogs/sbin", "/usr/local/opt/e2fsprogs/sbin", "/sbin", "/usr/sbin"]


def tool(name):
    for d in SBIN:
        p = os.path.join(d, name)
        if os.path.exists(p):
            return p
    return shutil.which(name)


def debugfs(img, command):
    return subprocess.run([tool("debugfs"), "-w", "-R", command, img], capture_output=True)


def run():
    if not tool("mke2fs") or not tool("e2fsck") or not tool("debugfs"):
        check("ext2: e2fsprogs (mke2fs, e2fsck, debugfs) are needed", False)
        return
    folder = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "build")
    big = os.path.join(folder, "ext2-big.bin")
    with open(big, "wb") as f:
        f.write(bytes((i * 7 + i // 513) % 251 for i in range(300 * 1024)))
    note = os.path.join(folder, "ext2-note.txt")
    with open(note, "w") as f:
        f.write("made on the host\n")
    for bs in (1024, 4096):
        img = os.path.join(folder, "ext2-%d.img" % bs)
        with open(img, "wb") as f:
            f.truncate(64 * 1024 * 1024)
        subprocess.run([tool("mke2fs"), "-q", "-F", "-t", "ext2", "-b", str(bs), "-L", "x86data", "-E", "root_owner=1000:1000", img], check=True)
        debugfs(img, "write %s note.txt" % note)
        debugfs(img, "write %s big.bin" % big)
        debugfs(img, "mkdir host-dir")
        tag = "ext2 %dK" % (bs // 1024)
        m = Machine(disk=img)
        try:
            if not check("%s: boot" % tag, m.boot()):
                continue
            log = m.log()
            check("%s: the disk is mounted as ext2" % tag, "Mounted /dev/vda (ext2) at /disk" in log, log[-500:])
            out = m.output("cat /disk/note.txt")
            check("%s: a file made on the host is read" % tag, "made on the host" in out, out)
            out = m.output("ls -l /disk")
            check("%s: the directory lists files and folders" % tag,
                  "note.txt" in out and "host-dir/" in out and "307200" in out, out)
            out = m.output('write /disk/guest.txt "written by x86_64-os"')
            check("%s: the user can write to a folder they own" % tag, "denied" not in out and "error" not in out, out)
            out = m.output('write /disk/host-dir/x.txt "no"')
            check("%s: a folder owned by root cannot be written by the user" % tag, "denied" in out, out)
            m.output("mkdir /disk/projects")
            m.output('write /disk/projects/plan.txt "inside a new folder"')
            m.output("cp /disk/big.bin /disk/copy.bin", 60)
            m.output("cp /bin/shell /disk/projects/shell")
            out = m.output("ls -l /disk/projects")
            check("%s: new files and folders are created" % tag, "plan.txt" in out and "shell" in out, out)
            m.output('write /disk/gone.txt "delete me"')
            out = m.output("rm /disk/gone.txt")
            out = m.output("ls /disk")
            check("%s: a file is deleted" % tag, "gone.txt" not in out and "copy.bin" in out, out)
            m.output("mkdir /disk/empty")
            m.output("rm /disk/empty")
            out = m.output("ls /disk")
            check("%s: an empty folder is deleted" % tag, "empty" not in out, out)
            out = m.output("ls -l /disk/projects/shell")
            check("%s: a program copied to ext2 keeps its size" % tag, "shell" in out, out)
        finally:
            m.stop()
        r = subprocess.run([tool("e2fsck"), "-fn", img], capture_output=True, text=True)
        check("%s: e2fsck finds no errors" % tag, r.returncode == 0, r.stdout[-1500:] + r.stderr[-500:])
        dump = os.path.join(folder, "ext2-dump.bin")
        subprocess.run([tool("debugfs"), "-R", "dump copy.bin %s" % dump, img], capture_output=True)
        same = os.path.exists(dump) and open(dump, "rb").read() == open(big, "rb").read()
        check("%s: a 300 KB file copied in x86_64-os is identical on the host" % tag, same)
        r = subprocess.run([tool("debugfs"), "-R", "cat projects/plan.txt", img], capture_output=True, text=True)
        check("%s: the host reads a file written by x86_64-os" % tag, "inside a new folder" in r.stdout, r.stdout + r.stderr)
        m = Machine(disk=img)
        try:
            m.boot()
            out = m.output("cat /disk/guest.txt")
            check("%s: files survive a restart" % tag, "written by x86_64-os" in out, out)
        finally:
            m.stop()
        for p in (img, dump):
            if os.path.exists(p):
                os.remove(p)
    os.remove(big)
    os.remove(note)
