import re
import time
from harness import Machine, check, PROMPT

DOCK_Y = 762
DOCK = {"Files": 432, "Settings": 692, "Software": 744, "Updates": 796, "Hardware": 848, "Recovery": 900,
        "Install": 952}
PANEL_LOCK = (1138, 298)


def answer(m, prompt, text, timeout=15):
    found = m.wait_for(prompt, timeout)
    m.type(text + "\n")
    return found


def open_app(m, name):
    m.move_to(DOCK[name], DOCK_Y)
    m.click()
    time.sleep(0.5)


def click(m, x, y):
    m.move_to(x, y)
    m.click()


def shell(m, command):
    click(m, 300, 68)
    return m.output(command)


def run():
    m = Machine()
    try:
        if not check("login: boot shows the login screen", m.boot(sign_in=False) and "login: greeter ready" in m.log()):
            return
        m.type("typed before sign in")
        check("login: the empty live password signs in", m.sign_in(), m.log()[-300:])
        out = m.output("echo after sign in")
        check("login: keys typed on the login screen do not reach the shell",
              "typed before sign in" not in out and "after sign in" in out, out)

        m.type("passwd\n")
        answer(m, r"New password: ", "Lake2026")
        answer(m, r"Retype new password: ", "Lake2026")
        m.wait_for(PROMPT, 20)
        click(m, *PANEL_LOCK)
        check("login: Lock Screen in the side panel locks the session", m.wait_for(r"login: greeter ready", 10))
        m.type("wrong-pass\n")
        check("login: a wrong password is refused", m.wait_for(r"session: sign-in failed for rabeya100x", 10))
        out = m.output("echo still locked", 5)
        check("login: the shell gets no keys while locked", "still locked" not in out, out)
        m.type("Lake2026\n")
        check("login: the right password unlocks the session", m.wait_for(r"session: rabeya100x signed in", 15))

        open_app(m, "Files")
        click(m, 610, 266)
        check("files: the sidebar opens Documents", m.wait_for(r"files: open /home/rabeya100x/Documents", 5))
        click(m, 960, 166)
        time.sleep(0.5)
        out = shell(m, "ls Documents")
        check("files: New Folder creates a folder", "New Folder/" in out, out)
        out = m.output("ls -l Documents")
        check("files: the new folder belongs to the user", re.search(r"d\S+ rabeya100x .*New Folder", out), out)

        open_app(m, "Software")
        click(m, 900, 225)
        found = m.wait_for(r"software: install (\w+)", 10)
        check("software: Install runs the package manager", found, m.log()[-300:])
        if found:
            time.sleep(3)
            out = shell(m, "ls /usr/local/bin")
            check("software: the package is installed", found.group(1) in out, out)

        open_app(m, "Updates")
        click(m, 630, 336)
        check("updates: Check for Updates compares installed packages", m.wait_for(r"updates: 0 available", 10),
              m.log()[-300:])

        open_app(m, "Hardware")
        check("hardware: opening the app detects the hardware", m.wait_for(r"hardware: \d+ working, \d+ limited", 10))
        click(m, 1160, 456)
        check("hardware: Run Diagnostics checks again", m.wait_for(r"hardware: \d+ working", 10))

        open_app(m, "Recovery")
        click(m, 660, 286)
        found = m.wait_for(r"recovery: fsck (\d+) files, \d+ folders, \d+ KB read, (\d+) errors?", 30)
        check("recovery: Check Filesystem reads every file without errors",
              found and int(found.group(1)) > 50 and found.group(2) == "0", m.log()[-300:])
        click(m, 660, 336)
        check("recovery: Export System Log saves the kernel log",
              m.wait_for(r"recovery: saved /home/rabeya100x/Documents/system-log.txt", 10), m.log()[-300:])
        out = shell(m, "grep Kernel Documents/system-log.txt")
        check("recovery: the saved log has the boot messages", "Kernel initialized" in out, out)

        open_app(m, "Settings")
        click(m, 650, 226)
        click(m, 895, 505)
        check("settings: Save writes /etc/config", m.wait_for(r"notify: Settings saved", 10), m.log()[-300:])
        out = shell(m, "cat /etc/config")
        check("settings: the theme is saved and other keys are kept",
              "theme=green" in out and "autologin=rabeya100x" in out, out)
    finally:
        m.stop()
