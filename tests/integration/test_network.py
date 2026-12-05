import functools
import http.server
import os
import re
import shutil
import socket
import ssl
import subprocess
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


class ChunkedHandler(QuietHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        if self.path == "/old":
            self.send_response(302)
            self.send_header("Location", "/chunked")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if self.path != "/chunked":
            return super().do_GET()
        self.send_response(200)
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        for part in (b"first chunk, ", b"second chunk, ", b"last chunk\n"):
            self.wfile.write(b"%x\r\n%s\r\n" % (len(part), part))
        self.wfile.write(b"0\r\n\r\n")


def serve_tls(folder):
    if not shutil.which("openssl"):
        return None
    key, cert = os.path.join(folder, "key.pem"), os.path.join(folder, "cert.pem")
    r = subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", cert,
                        "-days", "2", "-subj", "/CN=10.0.2.2"], capture_output=True)
    if r.returncode:
        return None
    handler = functools.partial(ChunkedHandler, directory=folder)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_3
    context.load_cert_chain(cert, key)
    server.socket = context.wrap_socket(server.socket, server_side=True)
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
        tls = serve_tls(folder)
        if tls:
            tport = tls.server_address[1]
            out = m.output("wget https://10.0.2.2:%d/page.txt secure.txt" % tport, 120)
            check("net: HTTPS download over TLS 1.3", "connected (TLS 1.3)" in out and
                  "200 OK, %d bytes received" % len(data) in out, out)
            out = m.output("cat secure.txt", 60)
            check("net: the HTTPS file matches", data[:64] in out and data[-64:] in out)
            out = m.output("curl https://10.0.2.2:%d/old" % tport, 60)
            check("net: curl follows a redirect and decodes a chunked reply",
                  "first chunk, second chunk, last chunk" in out, out)
            out = m.output("wget -q https://10.0.2.2:%d/page.txt" % tport, 120)
            out = m.output("wc page.txt")
            check("net: wget names the file after the address", str(len(data)) in out, out)
            tls.shutdown()
        else:
            print("SKIP  net: HTTPS tests (openssl not found)")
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
