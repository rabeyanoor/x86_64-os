import os
import re
import shutil
import json
import socket
import subprocess
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "x86_64-os.iso")
OVMF = os.path.join(ROOT, "build", "ovmf", "ovmf-code-x86_64.fd")
QEMU = os.environ.get("QEMU", "qemu-system-x86_64")
EXTRA = os.environ.get("QEMU_EXTRA", "").split()
PROMPT = r"[\w-]+@[\w.-]+:[^\n]*?[$#] "

KEYS = {'"': 'shift-apostrophe', '&': 'shift-7', '+': 'shift-equal', '*': 'shift-8',
        ' ': 'spc', '\n': 'ret', '/': 'slash', '-': 'minus', '.': 'dot', '%': 'shift-5',
        '_': 'shift-minus', ',': 'comma', '=': 'equal', ':': 'shift-semicolon',
        '(': 'shift-9', ')': 'shift-0', '^': 'shift-6', '!': 'shift-1', '?': 'shift-slash', '|': 'shift-backslash', '<': 'shift-comma', '>': 'shift-dot'}

results = []


def check(name, ok, detail=""):
    results.append((name, bool(ok)))
    print(("PASS  " if ok else "FAIL  ") + name + ("" if ok else "\n      " + str(detail)[-600:].replace("\n", "\n      ")))
    return ok


def make_disk(path):
    if not shutil.which("mkfs.fat"):
        return False
    with open(path, "wb") as f:
        f.truncate(64 * 1024 * 1024)
    return subprocess.run(["mkfs.fat", "-F", "32", "-n", "X86_64OS", path],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0


class Machine:
    def __init__(self, disk=None, network=False, hostfwd=None, qmp=False, cdrom=True, disk_bus="virtio", nic="virtio-net-pci", smp=None):
        self.dir = tempfile.mkdtemp(prefix="x86_64-os-test-")
        self.serial = os.path.join(self.dir, "serial.log")
        self.sock_path = os.path.join(self.dir, "monitor.sock")
        boot = ["-cdrom", ISO, "-boot", "d"] if cdrom else []
        if not cdrom and not any("pflash" in a for a in EXTRA):
            boot += ["-drive", "if=pflash,unit=0,format=raw,file=%s,readonly=on" % OVMF]
        smp = smp or int(os.environ.get("TEST_SMP", "1"))
        args = [QEMU, "-M", "q35", "-m", "512M", "-smp", str(smp), "-display", "none"] + boot + ["-no-reboot",
                "-serial", "file:" + self.serial,
                "-monitor", "unix:" + self.sock_path + ",server,nowait"]
        self.qmp_path = os.path.join(self.dir, "qmp.sock") if qmp else None
        self.qmp_file = None
        if qmp:
            args += ["-qmp", "unix:" + self.qmp_path + ",server,nowait"]
        if disk:
            device = {"virtio": "virtio-blk-pci,drive=disk0", "ahci": "ide-hd,drive=disk0,bus=ide.1",
                      "nvme": "nvme,drive=disk0,serial=x86os0001"}[disk_bus]
            args += ["-drive", "file=%s,if=none,format=raw,id=disk0" % disk, "-device", device]
        if network:
            netdev = "user,id=net0"
            if hostfwd:
                netdev += ",hostfwd=tcp:127.0.0.1:%d-:%d" % hostfwd
            args += ["-netdev", netdev, "-device", "%s,netdev=net0,romfile=" % nic]
        else:
            args += ["-nic", "none"]
        self.proc = subprocess.Popen(args + EXTRA, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.mark = 0
        self.mon = None
        self.mouse = [0, 0]

    def log(self):
        try:
            with open(self.serial, "rb") as f:
                return f.read().decode("utf-8", "replace")
        except FileNotFoundError:
            return ""

    def wait_for(self, pattern, timeout=20):
        end = time.time() + timeout
        while time.time() < end:
            m = re.search(pattern, self.log()[self.mark:])
            if m:
                self.mark += m.end()
                return m
            if self.proc.poll() is not None:
                break
            time.sleep(0.1)
        return None

    def boot(self, sign_in=True):
        if self.wait_for(PROMPT, 90) is None:
            return False
        if sign_in and "login: greeter ready" in self.log():
            return self.sign_in()
        return True

    def sign_in(self, password="", wait_greeter=False):
        if wait_greeter and not self.wait_for(r"login: greeter ready", 20):
            return False
        time.sleep(0.3)
        self.type(password + "\n") if password else self.key("ret", 0.2)
        return self.wait_for(r"session: \S+ signed in", 20) is not None

    def menu_visible(self):
        path = os.path.join(self.dir, "menu.ppm")
        self.monitor("screendump " + path, 0.5)
        try:
            with open(path, "rb") as f:
                data = f.read()
        except FileNotFoundError:
            return False
        body = data[data.index(b"255\n") + 4:] if b"255\n" in data else b""
        return sum(1 for b in body[::97] if b > 40) > 200

    def boot_entry(self, downs):
        end = time.time() + 40
        while time.time() < end:
            plain = re.sub(r"\x1b\[[0-9;=?]*[A-Za-z]", "", self.log())
            if "safe mode" in plain.lower():
                break
            self.key("esc", 0.3)
        else:
            return False
        self.mark = len(self.log())
        time.sleep(0.3)
        for _ in range(downs):
            self.key("down", 0.2)
        self.key("ret", 0.2)
        return self.boot()

    def monitor(self, command, wait=0.03):
        if self.mon is None:
            self.mon = socket.socket(socket.AF_UNIX)
            for _ in range(100):
                try:
                    self.mon.connect(self.sock_path)
                    break
                except OSError:
                    time.sleep(0.1)
            time.sleep(0.2)
            self.mon.setblocking(False)
        self.mon.sendall((command + "\n").encode())
        time.sleep(wait)
        try:
            self.mon.recv(65536)
        except BlockingIOError:
            pass

    def qmp(self, command, arguments=None):
        if self.qmp_file is None:
            s = socket.socket(socket.AF_UNIX)
            for _ in range(100):
                try:
                    s.connect(self.qmp_path)
                    break
                except OSError:
                    time.sleep(0.1)
            self.qmp_sock = s
            self.qmp_file = s.makefile("rw")
            self.qmp_file.readline()
            self.qmp("qmp_capabilities")
        msg = {"execute": command}
        if arguments:
            msg["arguments"] = arguments
        self.qmp_file.write(json.dumps(msg) + "\n")
        self.qmp_file.flush()
        while True:
            reply = json.loads(self.qmp_file.readline())
            if "return" in reply or "error" in reply:
                return reply

    def point_at(self, x, y, width=1280, height=800):
        events = [{"type": "abs", "data": {"axis": "x", "value": x * 32767 // (width - 1)}},
                  {"type": "abs", "data": {"axis": "y", "value": y * 32767 // (height - 1)}}]
        self.qmp("input-send-event", {"events": events})
        time.sleep(0.3)

    def key(self, name, wait=0.05):
        self.monitor("sendkey " + name, wait)

    def type(self, text):
        for ch in text:
            if ch in KEYS:
                key = KEYS[ch]
            elif ch.isupper():
                key = "shift-" + ch.lower()
            else:
                key = ch
            self.key(key, 0.04)

    def run(self, command, timeout=30):
        start = self.mark
        self.type(command + "\n")
        if not self.wait_for(PROMPT, timeout):
            return None
        return self.log()[start:self.mark]

    def output(self, command, timeout=30):
        out = self.run(command, timeout)
        return "" if out is None else out

    def move_to(self, x, y):
        if self.mouse == [0, 0]:
            self.mouse = [640, 400]
        while self.mouse != [x, y]:
            dx = max(-60, min(60, x - self.mouse[0]))
            dy = max(-60, min(60, y - self.mouse[1]))
            self.monitor("mouse_move %d %d" % (dx, dy), 0.05)
            self.mouse[0] += dx
            self.mouse[1] += dy
        time.sleep(0.2)

    def click(self):
        self.monitor("mouse_button 1", 0.08)
        self.monitor("mouse_button 0", 0.3)

    def double_click(self):
        self.monitor("mouse_button 1", 0.05)
        self.monitor("mouse_button 0", 0.08)
        self.monitor("mouse_button 1", 0.05)
        self.monitor("mouse_button 0", 1.0)

    def press(self):
        self.monitor("mouse_button 1", 0.2)

    def release(self):
        self.monitor("mouse_button 0", 0.4)

    def open_app(self, name):
        self.move_to(40, 15)
        self.click()
        self.wait_for(r"menu: open", 5)
        self.type(name + "\n")
        found = self.wait_for(r"menu: launch ([^\n]+)", 5)
        time.sleep(0.6)
        return found is not None

    def screendump(self, path):
        self.monitor("screendump " + path, 1.0)

    def stop(self):
        report = os.environ.get("UBSAN_LOG")
        if report:
            lines = [l for l in self.log().splitlines() if "UBSAN:" in l]
            if lines:
                with open(report, "a") as f:
                    f.write("\n".join(lines) + "\n")
        if self.mon:
            self.mon.close()
        if self.qmp_file:
            self.qmp_sock.close()
        self.proc.kill()
        self.proc.wait()
        shutil.rmtree(self.dir, ignore_errors=True)
