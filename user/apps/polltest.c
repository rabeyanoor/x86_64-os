#include <libc.h>

static int failed;

static void result(const char *name, int ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        failed = 1;
}

static void on_usr1(int sig) {
    (void)sig;
}

int main(void) {
    int p[2];
    pipe(p);
    struct pollfd fds[2] = { { p[0], POLLIN, 0 }, { p[1], POLLOUT, 0 } };
    int n = poll(fds, 2, 0);
    result("an empty pipe is writable but not readable",
           n == 1 && fds[0].revents == 0 && fds[1].revents == POLLOUT);

    write(p[1], "x", 1);
    n = poll(fds, 1, 0);
    result("a pipe with data is readable", n == 1 && (fds[0].revents & POLLIN));
    char c;
    read(p[0], &c, 1);

    uint64_t t0 = uptime_ms();
    n = poll(fds, 1, 300);
    uint64_t waited = uptime_ms() - t0;
    result("poll waits for its timeout when nothing happens", n == 0 && waited >= 290 && waited < 1000);

    int pid = fork();
    if (pid == 0) {
        sleep_ms(200);
        write(p[1], "late", 4);
        exit(0);
    }
    t0 = uptime_ms();
    n = poll(fds, 1, 5000);
    waited = uptime_ms() - t0;
    result("poll wakes up when data arrives", n == 1 && (fds[0].revents & POLLIN) && waited >= 150 && waited < 2000);
    waitpid(pid, 0, 0);
    char buf[8];
    read(p[0], buf, sizeof buf);

    close(p[1]);
    n = poll(fds, 1, 0);
    result("a pipe whose writer closed reports POLLHUP", n == 1 && (fds[0].revents & POLLHUP));
    close(p[0]);

    struct pollfd bad = { 13, POLLIN, 0 };
    result("a closed descriptor reports POLLNVAL", poll(&bad, 1, 0) == 1 && bad.revents == POLLNVAL);

    signal(SIGUSR1, on_usr1);
    pipe(p);
    pid = fork();
    if (pid == 0) {
        sleep_ms(200);
        kill(getppid(), SIGUSR1);
        exit(0);
    }
    struct pollfd w = { p[0], POLLIN, 0 };
    n = poll(&w, 1, -1);
    result("a signal interrupts poll with EINTR", n < 0 && errno == EINTR);
    waitpid(pid, 0, 0);
    close(p[0]);
    close(p[1]);

    int s = socket(SOCK_TCP);
    result("socket() returns a file descriptor", s >= 3);
    int64_t r = write(s, "x", 1);
    result("writing to an unconnected socket gives ENOTCONN", r < 0 && errno == ENOTCONN);
    int l = socket(SOCK_TCP);
    int ok = listen(l, 7070) == 0;
    struct pollfd lp = { l, POLLIN, 0 };
    result("a listening socket with no client is not readable", ok && poll(&lp, 1, 100) == 0);
    int copy = dup(l);
    close(l);
    result("a socket descriptor can be duplicated and closed", copy >= 0 && poll(&lp, 0, 0) == 0);
    close(copy);
    close(s);
    result("socket calls on a pipe give ENOTSOCK", pipe(p) == 0 && listen(p[0], 1) < 0 && errno == ENOTSOCK);

    puts(failed ? "polltest: FAILED" : "polltest: ok");
    return failed;
}
