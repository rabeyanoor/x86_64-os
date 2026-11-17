import re
import socket
import time
import urllib.request
from harness import Machine, check

MODELS = [("e1000", "100e"), ("e1000e", "10d3")]


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def fetch(url):
    for _ in range(20):
        try:
            with urllib.request.urlopen(url, timeout=10) as r:
                return r.status, r.read().decode(errors="replace")
        except OSError:
            time.sleep(0.5)
    return 0, ""


def run():
    for model, device in MODELS:
        port = free_port()
        m = Machine(network=True, hostfwd=(port, 8080), nic=model)
        try:
            if not check("%s: boot" % model, m.boot()):
                continue
            check("%s: the Intel driver finds the card and reads its MAC" % model,
                  re.search(r"\[OK\] Network: Intel e1000 \(%s\), MAC 52:54:00:" % device, m.log()), m.log()[-500:])
            dhcp = "Network: DHCP address 10.0.2.15" in m.log() or m.wait_for(r"Network: DHCP address 10\.0\.2\.15", 20)
            check("%s: DHCP gets an address" % model, dhcp, m.log()[-300:])
            out = m.output("ping 10.0.2.2", 30)
            check("%s: ping the gateway" % model, re.search(r"[1-9] received|bytes from 10\.0\.2\.2", out), out)
            out = m.output("httpd 8080 -n 2 &")
            m.wait_for(r"serving /var/www on port 8080", 10)
            status, body = fetch("http://127.0.0.1:%d/" % port)
            check("%s: the host downloads a page over TCP" % model, status == 200 and "x86_64-os" in body,
                  (status, body[:200]))
        finally:
            m.stop()
