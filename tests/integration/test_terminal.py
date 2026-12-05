import time
from harness import Machine, check


def run():
    m = Machine()
    try:
        if not check("terminal: boot", m.boot()):
            return
        m.output("echo remembered line")
        start = m.mark
        m.key("up")
        time.sleep(0.4)
        m.type("\n")
        out = m.output("", 10)
        check("terminal: the up arrow brings back the last command", "remembered line" in m.log()[start:], m.log()[start:])
        time.sleep(0.8)
        start = m.mark
        m.type("ech")
        m.key("tab")
        time.sleep(0.4)
        m.type("tab completed\n")
        m.wait_for(r"tab completed\n", 10)
        check("terminal: tab completes a command name", "echo tab completed" in m.log()[start:], m.log()[start:])
        start = m.mark
        m.type("cat /etc/mo")
        m.key("tab")
        time.sleep(0.4)
        m.type("\n")
        m.wait_for(r"commands", 10)
        check("terminal: tab completes a file path", "cat /etc/motd" in m.log()[start:], m.log()[start:])
        start = m.mark
        m.type("echo abc")
        m.key("left")
        m.key("left")
        m.type("X\n")
        out = m.output("", 10)
        check("terminal: the cursor keys edit the middle of a line", "aXbc" in m.log()[start:], m.log()[start:])
        start = m.mark
        m.type("echo wrong")
        m.key("ctrl-u")
        time.sleep(0.3)
        m.type("echo right\n")
        m.wait_for(r"right\n", 10)
        check("terminal: Ctrl+U clears the line", "\nright" in m.log()[start:] and "wrong\n" not in m.log()[start:],
              m.log()[start:])
        log = m.log()
        shell = log[log.find("signed in"):]
        check("terminal: the coloured prompt reaches the serial log as plain text",
              "\x1b[" not in shell and "rabeya100x@x86_64-os:~$" in shell, repr(shell[-300:]))
    finally:
        m.stop()
