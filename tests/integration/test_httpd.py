import socket
import time
import urllib.error
import urllib.request
from harness import Machine, check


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
                return r.status, r.read().decode(errors="replace"), r.headers.get("Server", "")
        except urllib.error.HTTPError as e:
            return e.code, e.read().decode(errors="replace"), e.headers.get("Server", "")
        except OSError:
            time.sleep(0.5)
    return 0, "", ""


def run():
    port = free_port()
    m = Machine(network=True, hostfwd=(port, 8080))
    try:
        if not check("httpd: boot with networking", m.boot()):
            return
        m.wait_for(r"Network: DHCP", 15)
        out = m.output("httpd 8080 -n 4 &")
        check("httpd: the server starts in the background", "running in the background" in out, out)
        m.wait_for(r"serving /var/www on port 8080", 10)
        status, body, server = fetch("http://127.0.0.1:%d/" % port)
        check("httpd: the host gets index.html over TCP (listen and accept)",
              status == 200 and "Hello from x86_64-os" in body and server == "x86_64-os-httpd", (status, body[:200]))
        status, body, _ = fetch("http://127.0.0.1:%d/nothing.html" % port)
        check("httpd: a missing page gives 404", status == 404, (status, body))
        status, body, _ = fetch("http://127.0.0.1:%d/../etc/config" % port)
        check("httpd: paths outside the web root are refused", status in (400, 403, 404) and "hostname" not in body, (status, body))
        m.output("write /var/www/x.txt hi")
        status, body, _ = fetch("http://127.0.0.1:%d/" % port)
        check("httpd: the server handles several connections in a row", status == 200, status)
        check("httpd: requests are logged in x86_64-os", m.wait_for(r"httpd: 10\.0\.2\.2 GET / 200", 10), m.log()[-400:])
    finally:
        m.stop()
