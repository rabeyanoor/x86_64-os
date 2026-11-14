import os
import re
import shutil
import subprocess
import tempfile
from harness import Machine, check, make_disk


def basics():
    m = Machine()
    try:
        if not check("fs: boot", m.boot()):
            return
        out = m.output("ls /")
        check("fs: root has the spec directories",
              all(d + "/" in out for d in ["bin", "boot", "dev", "etc", "home", "tmp"]), out)
        out = m.output("ls /home/rabeya100x")
        check("fs: the home folders exist", all(d + "/" in out for d in ["Desktop", "Documents", "Downloads", "Pictures"]), out)
        m.output("mkdir projects")
        m.output("cd projects")
        m.output("touch hello.txt")
        m.output('write hello.txt "Hello x86_64-os"')
        out = m.output("cat hello.txt")
        check("fs: spec example: mkdir, cd, touch, write, cat", "Hello x86_64-os" in out, out)
        out = m.output("ls")
        check("fs: ls lists the new file", "hello.txt" in out, out)
        out = m.output("pwd")
        check("fs: pwd shows the directory", "/home/rabeya100x/projects" in out, out)
        m.output("write -a hello.txt second line")
        out = m.output("cat hello.txt")
        check("fs: write -a appends", "Hello x86_64-os\nsecond line" in out.replace("\r", ""), out)
        out = m.output("ls -l")
        check("fs: ls -l shows mode, owner, size and time",
              re.search(r"-rw-r--r-- rabeya100x +28 \d{4}-\d\d-\d\d \d\d:\d\d hello\.txt", out), out)
        out = m.output("stat hello.txt")
        check("fs: stat shows metadata", "Size: 28 bytes" in out and "Mode: 644" in out and "Owner: rabeya100x" in out, out)
        m.output("cd ..")
        out = m.output("rm projects")
        check("fs: rm refuses a non-empty directory", "directory not empty" in out, out)
        m.output("rm projects/hello.txt")
        m.output("rm projects")
        out = m.output("ls")
        check("fs: rm deletes the file and the directory", "projects" not in out, out)
        out = m.output("cat /nope.txt")
        check("fs: missing file is reported", "no such file or directory" in out, out)
        out = m.output("cd /nope")
        check("fs: missing directory is reported", "no such directory" in out, out)
        out = m.output("cd /etc/config")
        check("fs: cd into a file is refused", "not a directory" in out, out)
        out = m.output("write /etc/config x")
        check("fs: permission: user cannot write a root file", "permission denied" in out, out)
        out = m.output("touch /bin/new")
        check("fs: permission: user cannot create files in /bin", "permission denied" in out, out)
        m.output("write secret.txt private")
        m.output("chmod 200 secret.txt")
        out = m.output("cat secret.txt")
        check("fs: chmod removes read permission", "permission denied" in out, out)
        out = m.output("chmod 644 /etc/config")
        check("fs: chmod on another user's file is refused", "operation not permitted" in out, out)
        out = m.output("mount")
        check("fs: mount lists ramfs and tmpfs", "on /        type ramfs" in out and "on /tmp     type tmpfs" in out, out)
        m.output("write /tmp/a.txt temp")
        out = m.output("cat /tmp/a.txt")
        check("fs: tmpfs is writable", "temp" in out, out)
        m.output("mkdir mnt")
        out = m.output("mount none /home/rabeya100x/mnt tmpfs")
        m.output("write mnt/inside.txt mounted")
        out = m.output("ls mnt")
        check("fs: mount a new tmpfs on a directory", "inside.txt" in out, out)
        out = m.output("umount /home/rabeya100x/mnt")
        out = m.output("ls mnt")
        check("fs: umount hides the mounted files again", "inside.txt" not in out, out)
        out = m.output("cat /dev/null")
        check("fs: /dev/null reads as empty", "@x86_64-os" not in out.split("cat /dev/null")[-1][:2])
    finally:
        m.stop()


def persistence():
    folder = tempfile.mkdtemp(prefix="x86_64-os-disk-")
    disk = os.path.join(folder, "disk.img")
    if not make_disk(disk):
        print("SKIP  disk tests (mkfs.fat not found)")
        return
    m = Machine(disk=disk)
    try:
        if not check("disk: boot with a virtio disk", m.boot()):
            return
        log = m.log()
        check("disk: virtio-blk is detected", "[OK] Disk: virtio-blk, 64 MB" in log, log[-400:])
        check("disk: FAT32 is mounted at /disk", "[OK] Mounted /dev/vda (fat32) at /disk" in log)
        check("disk: virtio-blk works from interrupts instead of polling",
              re.search(r"virtio-blk, 64 MB, IRQ \d+", log) and "virtio-blk now waits for interrupts" in log, log[-600:])
        m.output("mkdir /disk/docs")
        m.output('write /disk/docs/note.txt "saved on disk"')
        m.output("cp /bin/hello /disk/hello")
        m.output("touch /disk/gone.txt")
        m.output("rm /disk/gone.txt")
        m.output('write "/disk/My Notes.txt" "long name works"')
        m.output("mkdir /disk/Project-Files")
        m.output("write /disk/Project-Files/a_very_long_file_name_for_testing.txt deep")
        m.output("write /disk/README.TXT upper")
        m.output("write /disk/temporary-long-name.txt x")
        m.output("rm /disk/temporary-long-name.txt")
        out = m.output("ls /disk")
        check("disk: long and mixed-case file names are listed as written",
              "My Notes.txt" in out and "Project-Files/" in out and "README.TXT" in out, out)
        out = m.output('cat "/disk/my notes.txt"')
        check("disk: name lookup ignores case like FAT does", "long name works" in out, out)
        out = m.output("write /disk/bad?name x")
        check("disk: names with characters FAT forbids are refused", "invalid argument" in out, out)
        out = m.output("df")
        check("disk: df shows the disk", re.search(r"/disk +fat32 +\d+", out), out)
        out = m.output("umount /disk")
        out = m.output("ls /disk")
        check("disk: umount detaches the disk", "docs" not in out, out)
        out = m.output("mount /dev/vda /disk fat32")
        out = m.output("ls /disk")
        check("disk: mount attaches it again", "docs/" in out, out)
    finally:
        m.stop()
    m = Machine(disk=disk)
    try:
        m.boot()
        out = m.output("cat /disk/docs/note.txt")
        check("disk: a file survives a reboot", "saved on disk" in out, out)
        out = m.output("/disk/hello from disk")
        check("disk: a program copied to the disk runs after a reboot", "argv[2] = disk" in out, out)
        out = m.output("ls /disk")
        check("disk: a deleted file stays deleted", "gone.txt" not in out and "temporary-long-name" not in out, out)
        out = m.output('cat "/disk/My Notes.txt"')
        check("disk: a file with a long name survives a reboot", "long name works" in out, out)
        out = m.output("cat /disk/Project-Files/a_very_long_file_name_for_testing.txt")
        check("disk: a 37-character name in a long-named directory survives a reboot", "deep" in out, out)
    finally:
        m.stop()
    if shutil.which("fsck.fat"):
        r = subprocess.run(["fsck.fat", "-n", disk], capture_output=True, text=True)
        check("disk: fsck.fat finds no errors in the image", r.returncode == 0, r.stdout + r.stderr)
        r = subprocess.run(["fsck.fat", "-n", "-l", disk], capture_output=True, text=True)
        check("disk: Linux reads the long names x86_64-os wrote",
              "/My Notes.txt (MYNOTE~1.TXT)" in r.stdout and "a_very_long_file_name_for_testing.txt" in r.stdout, r.stdout)
    shutil.rmtree(folder, ignore_errors=True)


def run():
    basics()
    persistence()
