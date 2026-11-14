import functools
import http.server
import os
import shutil
import tempfile
import threading
from harness import Machine, check, ROOT


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def run():
    folder = tempfile.mkdtemp(prefix="x86_64-os-repo-")
    shutil.copy(os.path.join(ROOT, "build", "initrd", "var", "pkg", "expr.pkg"), folder)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(QuietHandler, directory=folder))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]
    m = Machine(network=True)
    try:
        if not check("pkg: boot", m.boot()):
            return
        m.wait_for(r"Network: DHCP", 10)
        out = m.output("pkg list")
        check("pkg: list shows the packages in /var/pkg with versions",
              all(n in out for n in ["banner", "guess", "expr"]) and "1.0" in out, out)
        out = m.output("pkg info guess")
        check("pkg: info shows the package metadata", "Description: Number guessing game" in out, out)
        out = m.output("pkg install banner")
        check("pkg: install a package from the local repository",
              "/usr/local/bin/banner" in out and "Installed banner 1.0: 1 files" in out, out)
        out = m.output("banner OS")
        check("pkg: the installed program runs from /usr/local/bin", out.count("#") > 20, out)
        out = m.output("ls -l /usr/local/bin")
        check("pkg: installed programs are executable", "-rwxr-xr-x rabeya100x" in out, out)
        out = m.output("pkg install http://10.0.2.2:%d/expr.pkg" % port, 60)
        check("pkg: install a package over the network", "Installed expr 1.1" in out, out)
        out = m.output("expr 2 * (3 + 4) ^ 2")
        check("pkg: the downloaded program works", "98" in out, out)
        out = m.output("pkg list")
        check("pkg: list marks installed packages", out.count("installed") == 2, out)
        out = m.output("pkg remove banner")
        check("pkg: remove deletes the package files", "removed /usr/local/bin/banner" in out, out)
        out = m.output("banner OS")
        check("pkg: a removed program is gone", "command not found" in out, out)
        out = m.output("pkg install nothing")
        check("pkg: unknown package is reported", "package not found" in out, out)
    finally:
        m.stop()
        server.shutdown()
        shutil.rmtree(folder, ignore_errors=True)
