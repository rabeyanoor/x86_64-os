#include <libc.h>

static int failed;

static void result(const char *name, int ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        failed = 1;
}

static void test_pipe_basic(void) {
    int p[2];
    char buf[16];
    int ok = pipe(p) == 0 && write(p[1], "hello", 5) == 5 && read(p[0], buf, sizeof buf) == 5
             && memcmp(buf, "hello", 5) == 0;
    close(p[1]);
    ok = ok && read(p[0], buf, sizeof buf) == 0;
    close(p[0]);
    result("pipe passes data and reports end of file", ok);
}

static void test_pipe_fork(void) {
    int p[2];
    if (pipe(p) < 0) {
        result("pipe between processes moves 100 KB", 0);
        return;
    }
    int pid = fork();
    if (pid == 0) {
        close(p[0]);
        char block[1000];
        for (int i = 0; i < 100; i++) {
            memset(block, 'a' + i % 26, sizeof block);
            if (write(p[1], block, sizeof block) != sizeof block)
                exit(1);
        }
        exit(0);
    }
    close(p[1]);
    char buf[700];
    uint64_t total = 0;
    int ok = 1;
    int64_t n;
    while ((n = read(p[0], buf, sizeof buf)) > 0) {
        for (int64_t i = 0; i < n; i++)
            if (buf[i] != 'a' + (int)((total + i) / 1000) % 26)
                ok = 0;
        total += n;
    }
    close(p[0]);
    int code = -1;
    waitpid(pid, &code, 0);
    result("pipe between processes moves 100 KB", ok && total == 100000 && code == 0);
}

static void test_broken_pipe(void) {
    int p[2];
    signal(SIGPIPE, SIG_IGN);
    pipe(p);
    close(p[0]);
    int r = write(p[1], "x", 1);
    signal(SIGPIPE, SIG_DFL);
    result("writing to a pipe with no reader gives EPIPE", r < 0 && errno == EPIPE);
    close(p[1]);
}

static void test_dup(void) {
    int fd = open("/tmp/fdtest.txt", O_WRITE | O_CREATE | O_TRUNC);
    int copy = dup(fd);
    int ok = fd >= 0 && copy >= 0 && copy != fd;
    ok = ok && write(fd, "abc", 3) == 3 && write(copy, "def", 3) == 3;
    close(fd);
    close(copy);
    char buf[16] = { 0 };
    fd = open("/tmp/fdtest.txt", O_READ);
    ok = ok && read(fd, buf, sizeof buf) == 6 && strcmp(buf, "abcdef") == 0;
    close(fd);
    result("dup shares the file position", ok);
}

static void test_dup2(void) {
    int saved = dup(1);
    int fd = open("/tmp/fdtest.txt", O_WRITE | O_CREATE | O_TRUNC);
    dup2(fd, 1);
    close(fd);
    printf("redirected");
    dup2(saved, 1);
    close(saved);
    char buf[32] = { 0 };
    fd = open("/tmp/fdtest.txt", O_READ);
    read(fd, buf, sizeof buf - 1);
    close(fd);
    result("dup2 redirects standard output", strcmp(buf, "redirected") == 0);
    result("dup2 rejects a bad descriptor", dup2(99, 1) < 0 && errno == EBADF);
}

static void test_lseek(void) {
    int fd = open("/tmp/fdtest.txt", O_WRITE | O_CREATE | O_TRUNC);
    write(fd, "0123456789", 10);
    int ok = lseek(fd, 0, SEEK_END) == 10 && lseek(fd, 4, SEEK_SET) == 4;
    write(fd, "XY", 2);
    ok = ok && lseek(fd, -3, SEEK_CUR) == 3;
    char buf[8] = { 0 };
    read(fd, buf, 4);
    ok = ok && strcmp(buf, "3XY6") == 0;
    ok = ok && lseek(fd, -1, SEEK_SET) < 0 && errno == EINVAL;
    close(fd);
    unlink("/tmp/fdtest.txt");
    result("lseek moves within a file (SET, CUR, END)", ok);
    int p[2];
    pipe(p);
    result("lseek on a pipe gives ESPIPE", lseek(p[0], 0, SEEK_SET) < 0 && errno == ESPIPE);
    close(p[0]);
    close(p[1]);
}

static void test_limits(void) {
    int fds[32], n = 0, r;
    while (n < 32 && (r = dup(0)) >= 0)
        fds[n++] = r;
    int p[2];
    int full = pipe(p) < 0 && errno == EMFILE;
    for (int i = 0; i < n; i++)
        close(fds[i]);
    int again = pipe(p) == 0;
    if (again) {
        close(p[0]);
        close(p[1]);
    }
    result("pipe fails cleanly when the descriptor table is full", full && again);
}

int main(void) {
    test_pipe_basic();
    test_pipe_fork();
    test_broken_pipe();
    test_dup();
    test_dup2();
    test_lseek();
    test_limits();
    puts(failed ? "fdtest: FAILED" : "fdtest: ok");
    return failed;
}
