import os
import socket
import time
import urllib.error
import urllib.request
from harness import Machine, check

PANEL_THEME = (1138, 326)
FIREWALL_TOGGLE = (940, 405)
TERMINAL_TITLE = (300, 68)


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def fetch_once(url, timeout=4):
    try:
        with urllib.request.urlopen(url, timeout=timeout) as r:
            return r.status
    except urllib.error.HTTPError as e:
        return e.code
    except OSError:
        return 0


def fetch(url):
    for _ in range(20):
        status = fetch_once(url)
        if status:
            return status
        time.sleep(0.5)
    return 0


def click(m, x, y):
    m.move_to(x, y)
    m.click()
    time.sleep(0.3)


def shell(m, command):
    click(m, *TERMINAL_TITLE)
    return m.output(command)


def run():
    port = free_port()
    m = Machine(network=True, hostfwd=(port, 8080))
    try:
        if not check("workspace: boot", m.boot()):
            return
        m.wait_for(r"Network: DHCP", 15)

        click(m, *PANEL_THEME)
        check("appearance: the panel switches to light mode", m.wait_for(r"desktop: light mode", 3))
        out = shell(m, "cat /etc/config")
        check("appearance: light mode is saved in /etc/config", "mode=light" in out, out)
        path = os.path.join(m.dir, "light.ppm")
        m.screendump(path)
        with open(path, "rb") as f:
            data = f.read()
        body = data[data.index(b"255\n") + 4:]
        bright = sum(1 for b in body[::101] if b > 160) / max(1, len(body[::101]))
        check("appearance: the light theme draws a bright screen", bright > 0.25, bright)
        click(m, *PANEL_THEME)
        check("appearance: the panel switches back to dark mode", m.wait_for(r"desktop: dark mode", 3))

        out = shell(m, "httpd 8080 &")
        m.wait_for(r"serving /var/www on port 8080", 10)
        url = "http://127.0.0.1:%d/" % port
        check("firewall: off by default, the web server answers", fetch(url) == 200)
        m.open_app("security")
        m.wait_for(r"wm: show Security", 5)
        click(m, *FIREWALL_TOGGLE)
        check("firewall: the Security app turns the firewall on", m.wait_for(r"security: firewall on", 3), m.log()[-300:])
        check("firewall: incoming connections are blocked", fetch_once(url, 3) != 200)
        click(m, *FIREWALL_TOGGLE)
        check("firewall: turning it off again", m.wait_for(r"security: firewall off", 3))
        check("firewall: incoming connections work again", fetch(url) == 200)
        m.move_to(40, 15)
        m.click()
        check("menu: the star in the top bar opens the application menu", m.wait_for(r"menu: open", 5))
        m.type("perf")
        m.key("ret", 0.5)
        check("menu: typing filters the apps and Enter opens the first one", m.wait_for(r"wm: show Performance", 5))
        check("performance: the monitor samples CPU and memory", m.wait_for(r"performance: sampling cpu \d+% ram \d+%", 5))
        for name, title in [("disks", "Disks"), ("help", "Help"), ("about", "About x86_64-os")]:
            check("menu: search opens %s" % title, m.open_app(name) and m.wait_for(r"wm: show %s" % title, 5))

        click(m, *TERMINAL_TITLE)
        m.key("f9", 0.5)
        check("windows: F9 maximises the focused window", m.wait_for(r"wm: snap Terminal max", 3), m.log()[-300:])
        m.key("f9", 0.5)
        m.key("f7", 0.5)
        check("windows: F7 snaps the window to the left half", m.wait_for(r"wm: snap Terminal left", 3))
        m.key("f8", 0.5)
        check("windows: F8 snaps the window to the right half", m.wait_for(r"wm: snap Terminal right", 3))
        m.key("f10", 0.5)
        check("windows: F10 arranges all windows in a grid", m.wait_for(r"wm: tiled \d+ windows", 3))

        m.key("f6", 0.5)
        check("workspaces: F6 opens the overview", m.wait_for(r"wm: overview open", 3))
        click(m, 492, 220)
        check("workspaces: clicking a workspace in the overview switches to it",
              m.wait_for(r"wm: desktop 2", 3) and m.wait_for(r"wm: overview closed", 3), m.log()[-300:])
        m.key("f2", 0.5)
        check("workspaces: F2 returns to workspace 1", m.wait_for(r"wm: desktop 1", 3))

    finally:
        m.stop()
