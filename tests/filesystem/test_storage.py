import os
import re
import shutil
import subprocess
from harness import Machine, check, make_disk

BUSES = [("ahci", r"\[OK\] Disk sda: SATA \(AHCI\), QEMU HARDDISK, 64 MB"),
         ("nvme", r"\[OK\] Disk nvme0: NVMe, QEMU NVMe Ctrl, 64 MB")]


def run():
    folder = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "build")
    for bus, pattern in BUSES:
        disk = os.path.join(folder, "storage-%s.img" % bus)
        if not make_disk(disk):
            check("%s: mkfs.fat is needed for this test" % bus, False)
            continue
        m = Machine(disk=disk, disk_bus=bus)
        try:
            if not check("%s: boot with the disk" % bus, m.boot()):
                continue
            log = m.log()
            check("%s: the driver finds the disk with its model and size" % bus, re.search(pattern, log), log[-600:])
            check("%s: the FAT32 file system is mounted at /disk" % bus, "Mounted /dev/vda (fat32) at /disk" in log,
                  log[-600:])
            m.output('write /disk/proof.txt "written through %s"' % bus)
            out = m.output("cat /disk/proof.txt")
            check("%s: a file is written and read back" % bus, "written through %s" % bus in out, out)
            m.output("cp /bin/hello /disk/hello")
            out = m.output("ls -l /disk")
            check("%s: a larger binary file is copied" % bus, "hello" in out, out)
        finally:
            m.stop()
        if shutil.which("mcopy"):
            r = subprocess.run(["mtype", "-i", disk, "::proof.txt"], capture_output=True, text=True)
            check("%s: the host reads the file from the image" % bus, "written through %s" % bus in r.stdout,
                  r.stdout + r.stderr)
            r = subprocess.run(["fsck.fat", "-n", disk], capture_output=True, text=True)
            check("%s: the file system is consistent (fsck.fat)" % bus, r.returncode == 0, r.stdout + r.stderr)
        m = Machine(disk=disk, disk_bus=bus)
        try:
            m.boot()
            out = m.output("cat /disk/proof.txt")
            check("%s: the file is still there after a restart" % bus, "written through %s" % bus in out, out)
            out = m.output("/disk/hello")
            check("%s: a program runs from the disk" % bus, "Hello" in out or "hello" in out, out)
        finally:
            m.stop()
            os.remove(disk)
