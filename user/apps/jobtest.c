#include <libc.h>

static int failed;
static volatile int caught;

static void result(const char *name, int ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        failed = 1;
}

static void on_tstp(int sig) {
    (void)sig;
    caught++;
}

static int spin_child(int pgid) {
    int pid = fork();
    if (pid == 0) {
        setpgid(0, pgid);
        for (;;)
            sleep_ms(10);
    }
    setpgid(pid, pgid ? pgid : pid);
    return pid;
}

static int state_of(int pid) {
    struct proc_info list[64];
    int n = ps(list, 64);
    for (int i = 0; i < n; i++)
        if (list[i].pid == pid)
            return list[i].state;
    return -1;
}

int main(void) {
    int me = getpid();
    int pgid = getpgrp(), sid = getsid(0);
    result("a program knows its process group and session", pgid > 0 && sid > 0 && getpgid(me) == pgid);
    result("the foreground job owns the terminal", tcgetpgrp(0) == pgid);

    int a = spin_child(0);
    result("setpgid puts a child in a group of its own", getpgid(a) == a && getsid(a) == sid);

    int status = 0;
    kill(a, SIGSTOP);
    int r = waitpid(a, &status, WUNTRACED);
    result("SIGSTOP stops a program and waitpid reports it",
           r == a && WIFSTOPPED(status) && WSTOPSIG(status) == SIGSTOP && state_of(a) == PROC_STOPPED);
    kill(a, SIGCONT);
    r = waitpid(a, &status, WCONTINUED);
    sleep_ms(30);
    result("SIGCONT continues it and waitpid reports that", r == a && WIFCONTINUED(status) && state_of(a) != PROC_STOPPED);
    kill(a, SIGSTOP);
    waitpid(a, &status, WUNTRACED);
    kill(a, SIGTERM);
    waitpid(a, &status, 0);
    result("a stopped program can still be terminated", status == -SIGTERM);

    int b = spin_child(0), c = spin_child(b);
    result("a second child joins the first one's group", getpgid(c) == b);
    kill(-b, SIGTERM);
    int sb = 0, sc = 0;
    waitpid(b, &sb, 0);
    waitpid(c, &sc, 0);
    result("kill with a negative pid signals the whole group", sb == -SIGTERM && sc == -SIGTERM);

    int d = spin_child(0);
    int e = spin_child(d);
    int got = 0, s;
    kill(-d, SIGSTOP);
    for (int i = 0; i < 2; i++)
        if (waitpid(-d, &s, WUNTRACED) > 0 && WIFSTOPPED(s))
            got++;
    result("waitpid on a group sees every member stop", got == 2);
    kill(-d, SIGKILL);
    waitpid(d, &s, 0);
    waitpid(e, &s, 0);

    caught = 0;
    signal(SIGTSTP, on_tstp);
    raise(SIGTSTP);
    signal(SIGTSTP, SIG_DFL);
    result("a program can catch SIGTSTP", caught == 1);

    int f = fork();
    if (f == 0) {
        int ok = setsid() == getpid() && getsid(0) == getpid() && getpgrp() == getpid();
        int again = setsid() < 0 && errno == EPERM;
        exit(ok && again ? 0 : 1);
    }
    waitpid(f, &status, 0);
    result("setsid makes a new session and a leader cannot do it twice", status == 0);

    result("setpgid cannot move a process into another session's group",
           setpgid(0, 1) < 0 && errno == EPERM);

    int g = fork();
    if (g == 0) {
        setpgid(0, 0);
        char buf[8];
        int64_t n = read(0, buf, sizeof buf);
        exit(n < 0 ? 2 : 0);
    }
    setpgid(g, g);
    r = waitpid(g, &status, WUNTRACED);
    result("a background read from the terminal stops with SIGTTIN",
           r == g && WIFSTOPPED(status) && WSTOPSIG(status) == SIGTTIN);
    kill(g, SIGKILL);
    waitpid(g, &status, 0);

    int h = fork();
    if (h == 0) {
        setpgid(0, 0);
        signal(SIGTTIN, SIG_IGN);
        char buf[8];
        int64_t n = read(0, buf, sizeof buf);
        exit(n < 0 && errno == EIO ? 0 : 1);
    }
    setpgid(h, h);
    waitpid(h, &status, 0);
    result("with SIGTTIN ignored a background read fails with EIO", status == 0);

    puts(failed ? "jobtest: FAILED" : "jobtest: ok");
    return failed;
}
