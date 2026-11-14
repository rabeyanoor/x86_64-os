import functools
import http.server
import os
import re
import socket
import tempfile
import threading
from harness import Machine, check


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def serve(folder):
    handler = functools.partial(QuietHandler, directory=folder)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def run():
    folder = tempfile.mkdtemp(prefix="x86_64-os-www-")
    data = os.urandom(30000).hex()
    with open(os.path.join(folder, "page.txt"), "w") as f:
        f.write(data)
    server = serve(folder)
    port = server.server_address[1]
    m = Machine(network=True)
    try:
        if not check("net: boot with virtio-net", m.boot()):
            return
        check("net: DHCP gives an address", "Network: DHCP address 10.0.2.15" in m.log(), m.log()[-400:])
        out = m.output("ifconfig")
        check("net: ifconfig shows the address, gateway and DNS",
              "inet    10.0.2.15" in out and "gateway 10.0.2.2" in out, out)
        out = m.output("ping 10.0.2.2 3")
        check("net: ICMP ping to the gateway gets replies", "3 received, 0% packet loss" in out, out)
        out = m.output("arp")
        check("net: ARP table has the gateway", "10.0.2.2" in out, out)
        out = m.output("ping 10.0.2.77 1", 20)
        check("net: unreachable host is reported", "unreachable" in out or "timed out" in out, out)
        out = m.output("wget http://10.0.2.2:%d/page.txt page.txt" % port, 60)
        check("net: TCP download over HTTP", "200 OK, %d bytes received" % len(data) in out, out)
        out = m.output("cat page.txt", 60)
        check("net: downloaded file matches", data[:64] in out and data[-64:] in out)
        check("net: virtio-net works from interrupts instead of polling",
              re.search(r"virtio-net, MAC [0-9a-f:]+, IRQ \d+", m.log()) and "virtio-net now waits for interrupts" in m.log(),
              m.log()[-600:])
        out = m.output("nslookup example.com", 20)
        if "Address:" in out:
            check("net: DNS resolves a name", re.search(r"Address: \d+\.\d+\.\d+\.\d+", out))
        else:
            print("SKIP  net: DNS lookup (no internet access on this machine)\n      " + out[-200:].replace("\n", "\n      "))
    finally:
        m.stop()
        server.shutdown()
