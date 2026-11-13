#include <libc.h>

static int failed;
static volatile int got, last_sig, depth_seen;
static volatile double fpu_value;

static void result(const char *name, int ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        failed = 1;
}

static void on_signal(int sig) {
    got++;
    last_sig = sig;
}

static void clobber_fpu(int sig) {
    volatile double x = 1.0;
    for (int i = 0; i < 50; i++)
        x = x * 3.5 + sig;
    fpu_value = x;
    got++;
}

static void on_segv(int sig) {
    (void)sig;
    exit(42);
}

static void on_usr2(int sig) {
    (void)sig;
    sigset_t now;
    sigprocmask(SIG_BLOCK, 0, &now);
    depth_seen = (now & sigmask(SIGUSR2)) != 0;
}

static int child_status(int sig) {
    int pid = fork();
    if (pid == 0) {
        for (;;)
            sleep_ms(100);
    }
    sleep_ms(200);
    kill(pid, sig);
    int code = 0;
    waitpid(pid, &code, 0);
    return code;
}

int main(void) {
    signal(SIGUSR1, on_signal);
    raise(SIGUSR1);
    result("a handler runs for a signal sent to itself", got == 1 && last_sig == SIGUSR1);

    sigset_t set = sigmask(SIGUSR1), old;
    sigprocmask(SIG_BLOCK, &set, &old);
    raise(SIGUSR1);
    int blocked = got == 1;
    sigprocmask(SIG_SETMASK, &old, 0);
    result("a blocked signal waits until it is unblocked", blocked && got == 2);

    signal(SIGUSR2, on_usr2);
    raise(SIGUSR2);
    sigset_t after;
    sigprocmask(SIG_BLOCK, 0, &after);
    result("a signal is blocked while its handler runs", depth_seen == 1 && !(after & sigmask(SIGUSR2)));

    volatile double mine = 2.25;
    signal(SIGALRM, clobber_fpu);
    for (int i = 0; i < 5; i++)
        raise(SIGALRM);
    result("registers and FPU state survive a handler", mine == 2.25 && got == 7 && fpu_value > 1000);

    got = 0;
    int pid = fork();
    if (pid == 0) {
        volatile uint64_t n = 0;
        while (got < 1)
            n++;
        exit(got == 1 && last_sig == SIGUSR1 && n > 0 ? 0 : 1);
    }
    sleep_ms(100);
    kill(pid, SIGUSR1);
    int code = -1;
    waitpid(pid, &code, 0);
    result("a signal interrupts a busy loop and the loop goes on", code == 0);

    result("SIGTERM ends a program by default", child_status(SIGTERM) == -SIGTERM);
    pid = fork();
    if (pid == 0) {
        signal(SIGTERM, SIG_IGN);
        for (;;)
            sleep_ms(100);
    }
    sleep_ms(200);
    kill(pid, SIGTERM);
    sleep_ms(200);
    int alive = waitpid(pid, &code, WNOHANG) == 0;
    kill(pid, SIGKILL);
    waitpid(pid, &code, 0);
    result("SIG_IGN ignores SIGTERM and SIGKILL still ends it", alive && code == -SIGKILL);

    pid = fork();
    if (pid == 0) {
        signal(SIGSEGV, on_segv);
        *(volatile int *)0 = 1;
        exit(0);
    }
    waitpid(pid, &code, 0);
    result("a SIGSEGV handler catches a bad pointer", code == 42);

    pid = fork();
    if (pid == 0) {
        signal(SIGUSR1, on_signal);
        int r = sleep_ms(5000);
        exit(r < 0 && errno == EINTR && got > 0 ? 0 : 1);
    }
    sleep_ms(200);
    kill(pid, SIGUSR1);
    waitpid(pid, &code, 0);
    result("a signal wakes a sleeping program with EINTR", code == 0);

    got = 0;
    signal(SIGCHLD, on_signal);
    pid = fork();
    if (pid == 0)
        exit(0);
    waitpid(pid, &code, 0);
    result("SIGCHLD arrives when a child exits", got >= 1 && last_sig == SIGCHLD);
    signal(SIGCHLD, SIG_DFL);

    int p[2];
    pipe(p);
    pid = fork();
    if (pid == 0) {
        close(p[0]);
        for (;;)
            write(p[1], "data", 4);
    }
    close(p[1]);
    char buf[16];
    read(p[0], buf, sizeof buf);
    close(p[0]);
    waitpid(pid, &code, 0);
    result("writing to a closed pipe ends the writer with SIGPIPE", code == -SIGPIPE);

    result("SIGKILL cannot be caught", signal(SIGKILL, on_signal) == SIG_ERR && errno == EINVAL);
    result("kill with signal 0 checks that a process exists", kill(getpid(), 0) == 0 && kill(9999, 0) < 0 && errno == ESRCH);

    puts(failed ? "sigtest: FAILED" : "sigtest: ok");
    return failed;
}
