import os
import shutil
import subprocess
import time
from harness import Machine, check, PROMPT

harness_check = check

WELCOME_INSTALL = (835, 348)
NEXT = (930, 512)
AGREE = (500, 325)


def click(m, x, y):
    m.move_to(x, y)
    m.click()
    time.sleep(0.4)


def tty_login(m, user, password):
    if "x86_64-os login: " not in m.log() and not m.wait_for(r"x86_64-os login: ", 30):
        return False
    time.sleep(0.3)
    m.type(user + "\n")
    m.wait_for(r"Password: ", 10)
    m.type(password + "\n")
    return m.wait_for(PROMPT, 20) is not None


def host_checks(disk):
    if shutil.which("sgdisk"):
        out = subprocess.run(["sgdisk", "-v", disk], capture_output=True, text=True).stdout
        check("installer: the GPT is valid (sgdisk -v)", "No problems found" in out, out)
        out = subprocess.run(["sgdisk", "-i", "1", disk], capture_output=True, text=True).stdout
        check("installer: partition 1 is an EFI System partition", "C12A7328-F81F-11D2-BA4B-00A0C93EC93B" in out, out)
    if shutil.which("fsck.fat"):
        with open(disk, "rb") as f:
            data = f.read()
        part = disk + ".part"
        first = int.from_bytes(data[512 + 72:512 + 80], "little") * 512
        start = int.from_bytes(data[first + 32:first + 40], "little")
        end = int.from_bytes(data[first + 40:first + 48], "little")
        with open(part, "wb") as f:
            f.write(data[start * 512:(end + 1) * 512])
        r = subprocess.run(["fsck.fat", "-n", part], capture_output=True, text=True)
        check("installer: the EFI partition passes fsck.fat", r.returncode == 0, r.stdout + r.stderr)
        os.remove(part)


def run():
    run_on("virtio")
    run_on("nvme")


def run_on(bus):
    global check
    plain = harness_check
    check = plain if bus == "virtio" else (lambda name, ok, detail="": plain(name.replace(":", " (nvme):", 1), ok, detail))
    folder = os.path.dirname(os.path.abspath(__file__))
    disk = os.path.join(folder, "..", "..", "build", "install-test-%s.img" % bus)
    with open(disk, "wb") as f:
        f.truncate(64 * 1024 * 1024)

    m = Machine(disk=disk, disk_bus=bus)
    try:
        if not check("installer: live boot with an empty disk", m.boot()):
            return
        m.open_app("Install")
        click(m, *WELCOME_INSTALL)
        check("installer: the welcome page leads to the language page", m.wait_for(r"installer: page Language", 5))
        click(m, *NEXT)
        check("installer: the language page leads to the keyboard page", m.wait_for(r"installer: page Keyboard", 5))
        m.type("test keys")
        click(m, *NEXT)
        check("installer: the keyboard page leads to the network page", m.wait_for(r"installer: page Network", 5))
        click(m, *NEXT)
        check("installer: the network page leads to disk selection", m.wait_for(r"installer: page Disk", 5))
        click(m, *NEXT)
        for text in ["Alice Test", "Bad Name", "pass1234", "pass1234"]:
            m.type(text + "\n")
            time.sleep(0.2)
        check("installer: an invalid username is refused", not m.wait_for(r"installer: page Summary", 2))
        click(m, 600, 255)
        for _ in range(8):
            m.key("backspace", 0.03)
        m.type("alice\n")
        click(m, 600, 375)
        m.type("\n")
        check("installer: a valid account goes to the summary", m.wait_for(r"installer: page Summary", 5))
        click(m, *NEXT)
        check("installer: Install stays disabled until erasing is confirmed",
              not m.wait_for(r"installer: page Install", 2))
        click(m, *AGREE)
        click(m, *NEXT)
        found = m.wait_for(r"installer: (done|failed.*)", 180)
        check("installer: the installation finishes", found and found.group(1) == "done", m.log()[-800:])
        log = m.log()
        check("installer: GPT, FAT32, boot loader, system and user are written",
              all(k in log for k in ["installer: partition 1 at sector 2048", "installer: formatted FAT32",
                                     "copied /disk/EFI/BOOT/BOOTX64.EFI", "copied /disk/boot/kernel.elf",
                                     "copied /disk/boot/initrd.tar", "installer: user alice created"]), log[-800:])
        check("installer: every copied file is read back and verified", "installer: verified 4 files" in log, log[-400:])
    finally:
        m.stop()

    host_checks(disk)

    m = Machine(disk=disk, cdrom=False, disk_bus=bus)
    try:
        ok = m.wait_for(r"login: greeter ready", 90)
        check("installed: the disk boots with UEFI without the ISO", ok and "installed=on" in m.log(), m.log()[-600:])
        check("installed: the accounts are loaded from the disk",
              "[OK] Installed system: 4 settings files loaded" in m.log(), m.log()[-600:])
        time.sleep(0.5)
        m.type("wrong\n")
        check("installed: the login screen refuses a wrong password",
              m.wait_for(r"session: sign-in failed for alice", 10))
        check("installed: the login screen accepts the chosen password", m.sign_in("pass1234"), m.log()[-300:])
        check("installed: the text console asks for a login", tty_login(m, "alice", "pass1234"), m.log()[-300:])
        out = m.output("whoami")
        check("installed: the session runs as the new user", "alice (uid 1000)" in out, out)
        out = m.output("pwd")
        check("installed: the home folder is on the disk", "/disk/home/alice" in out, out)
        m.output('write note.txt "kept after restart"')
        m.type("passwd\n")
        m.wait_for(r"Current password: ", 10)
        m.type("pass1234\n")
        m.wait_for(r"New password: ", 10)
        m.type("Lake2026\n")
        m.wait_for(r"Retype new password: ", 10)
        m.type("Lake2026\n")
        out = m.output("echo changed")
        check("installed: passwd changes the password", "password for alice changed" in m.log(), out)
    finally:
        m.stop()

    m = Machine(disk=disk, cdrom=False, disk_bus=bus)
    try:
        m.wait_for(r"login: greeter ready", 90)
        time.sleep(0.5)
        check("installed: after a restart the new password works", m.sign_in("Lake2026"), m.log()[-300:])
        tty_login(m, "alice", "Lake2026")
        out = m.output("cat note.txt")
        check("installed: files in the home folder survive a restart", "kept after restart" in out, out)
    finally:
        m.stop()
        os.remove(disk)
