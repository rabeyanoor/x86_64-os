import re
from harness import Machine, check, PROMPT


def answer(m, prompt, text, timeout=15):
    found = m.wait_for(prompt, timeout)
    m.type(text + "\n")
    return found


def finish(m, timeout=20):
    start = m.mark
    m.wait_for(PROMPT, timeout)
    return m.log()[start:m.mark]


def run():
    m = Machine()
    try:
        if not check("accounts: boot logs in the live user", m.boot()):
            return
        out = m.output("id")
        check("accounts: the live user is an administrator", "uid=1000(rabeya100x)" in out and "admin=yes" in out, out)
        out = m.output("ls -l /bin/su")
        check("accounts: su is a setuid program owned by root", re.search(r"-rwsr-xr-x root", out), out)
        out = m.output("cat /etc/shadow")
        check("accounts: a normal user cannot read /etc/shadow", "permission denied" in out.lower(), out)
        out = m.output("useradd alice")
        check("accounts: a normal user cannot add users", "only root" in out, out)

        out = m.output("su")
        out = m.output("whoami")
        check("accounts: su makes the live administrator root", "root (uid 0)" in out, out)
        out = m.output("useradd -a alice")
        check("accounts: root adds a user with a home directory", "added alice (uid 1001, home /home/alice)" in out, out)
        out = m.output("ls -l /home")
        check("accounts: the new home belongs to the new user", re.search(r"drwxr-xr-x alice .* alice/", out), out)
        m.type("passwd alice\n")
        answer(m, r"New password: ", "Secret42")
        answer(m, r"Retype new password: ", "Secret42")
        out = finish(m)
        check("accounts: root sets a password", "password for alice changed" in out, out)
        check("accounts: the typed password is not shown", "Secret42" not in m.log(), out)
        out = m.output("cat /etc/shadow")
        check("accounts: the password is stored as a salted hash", re.search(r"alice:\$5\$[0-9a-f]{16}\$[0-9a-f]{64}", out), out)
        m.type("login\n")
        answer(m, r"login: ", "alice")
        answer(m, r"Password: ", "wrong")
        found = m.wait_for(r"Login incorrect", 15)
        check("accounts: login refuses a wrong password", found, m.log()[-300:])
        answer(m, r"login: ", "alice")
        answer(m, r"Password: ", "Secret42")
        found = m.wait_for(r"Welcome, alice", 15)
        check("accounts: login accepts the right password", found, m.log()[-300:])
        m.wait_for(PROMPT, 15)
        out = m.output("id")
        check("accounts: the login session runs as the user", "uid=1001(alice)" in out, out)
        out = m.output("pwd")
        check("accounts: the session starts in the user's home", "/home/alice" in out, out)
        out = m.output("exit")
        out = m.output("exit")

        out = m.output("whoami")
        check("accounts: exit returns to the live user", "rabeya100x (uid 1000)" in out, out)
        m.type("su alice\n")
        answer(m, r"Password: ", "nope")
        out = finish(m)
        check("accounts: su refuses a wrong password", "Authentication failure" in out, out)
        m.type("su alice\n")
        answer(m, r"Password: ", "Secret42")
        finish(m)
        out = m.output("whoami")
        check("accounts: su with the right password switches user", "alice (uid 1001)" in out, out)
        out = m.output("passwd rabeya100x")
        check("accounts: a user cannot change another user's password", "only root" in out, out)
        m.type("passwd\n")
        answer(m, r"Current password: ", "Secret42")
        answer(m, r"New password: ", "Better77")
        answer(m, r"Retype new password: ", "Different")
        out = finish(m)
        check("accounts: passwd checks that both passwords match", "do not match" in out, out)
        m.type("passwd\n")
        answer(m, r"Current password: ", "Secret42")
        answer(m, r"New password: ", "Better77")
        answer(m, r"Retype new password: ", "Better77")
        out = finish(m)
        check("accounts: a user changes their own password", "password for alice changed" in out, out)
        m.type("su\n")
        answer(m, r"Your password: ", "Better77")
        finish(m)
        out = m.output("whoami")
        check("accounts: an administrator becomes root with their own password", "root (uid 0)" in out, out)
        m.output("exit")
        m.output("exit")
        out = m.output("whoami")
        check("accounts: leaving su returns to the previous user", "rabeya100x (uid 1000)" in out, out)
    finally:
        m.stop()
