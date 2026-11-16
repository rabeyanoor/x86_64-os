import functools
import http.server
import os
import shutil
import tempfile
import tarfile
import threading
from harness import Machine, check, ROOT


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def run():
    folder = tempfile.mkdtemp(prefix="x86_64-os-repo-")
    shutil.copy(os.path.join(ROOT, "build", "initrd", "var", "pkg", "expr.pkg"), folder)
    manifest = os.path.join(folder, "MANIFEST")
    with open(manifest, "w") as f:
        f.write("name=banner\nversion=2.0\ndescription=Banner, newer build\ncategory=Utilities\n")
    with tarfile.open(os.path.join(folder, "banner2.pkg"), "w", format=tarfile.USTAR_FORMAT) as tar:
        tar.add(manifest, "MANIFEST")
        tar.add(os.path.join(ROOT, "build", "pkg", "banner", "bin", "banner"), "bin/banner")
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
        check("xpm: a downloaded package is checked against the repository index", "Verified expr 1.1" in out, out)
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
        out = m.output("xpm search game")
        check("xpm: search finds packages by category and description", "guess" in out and "life" in out, out)
        out = m.output("xpm info fetch")
        check("xpm: info shows the category and the SHA-256", "Category:    Utilities" in out and "SHA-256:" in out, out)
        out = m.output("xpm install fetch")
        check("xpm: install verifies the package first", "Verified fetch 1.0" in out and "Installed fetch" in out, out)
        out = m.output("fetch")
        check("xpm: the fetch package shows the system summary", "OS:" in out and "x86_64-os" in out, out)
        out = m.output("xpm verify fetch")
        check("xpm: verify checks the installed files", "fetch: 1 files, 0 missing, repository copy verified" in out, out)
        out = m.output("xpm update")
        check("xpm: update reports that everything is current", "up to date" in out, out)
        m.output("cp /var/pkg/guess.pkg /tmp/guess.pkg")
        m.output("echo tampered >> /tmp/guess.pkg")
        out = m.output("xpm install /tmp/guess.pkg")
        check("xpm: a modified package is refused", "does not match the repository index" in out, out)
        out = m.output("ls /usr/local/bin")
        check("xpm: nothing from the refused package is installed", "guess" not in out, out)
        m.output("xpm install banner")
        out = m.output("xpm install http://10.0.2.2:%d/banner2.pkg" % port, 60)
        check("xpm: an upgrade keeps the earlier version", "Kept banner 1.0 for rollback" in out
              and "Installed banner 2.0" in out, out)
        check("xpm: a package outside the index is flagged", "cannot be verified" in out, out)
        out = m.output("xpm rollback banner")
        check("xpm: rollback restores the earlier version", "Rolled back banner to 1.0" in out, out)
        out = m.output("xpm info banner")
        check("xpm: the restored version is recorded", "Installed:   1.0" in out, out)
        out = m.output("banner OK")
        check("xpm: the restored program runs", out.count("#") > 10, out)
        out = m.output("xpm rollback banner")
        check("xpm: a second rollback has nothing to restore", "no earlier version" in out, out)
    finally:
        m.stop()
        server.shutdown()
        shutil.rmtree(folder, ignore_errors=True)
