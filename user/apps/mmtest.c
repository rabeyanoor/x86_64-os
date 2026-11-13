#include <libc.h>

#define PAGE 4096

static int failed;

static void result(const char *name, int ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        failed = 1;
}

static int child_faults(void (*fn)(void *), void *arg) {
    int pid = fork();
    if (pid == 0) {
        fn(arg);
        exit(0);
    }
    int code = 0;
    waitpid(pid, &code, 0);
    return code != 0;
}

static void touch_read(void *p) {
    volatile char c = *(volatile char *)p;
    (void)c;
}

static void touch_write(void *p) {
    *(volatile char *)p = 1;
}

static void run_code(void *p) {
    ((void (*)(void))p)();
}

int main(void) {
    char *a = mmap(0, 16 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    int ok = a != MAP_FAILED;
    for (int i = 0; ok && i < 16 * PAGE; i++)
        ok = a[i] == 0;
    for (int i = 0; ok && i < 16; i++)
        a[i * PAGE] = (char)i;
    for (int i = 0; ok && i < 16; i++)
        ok = a[i * PAGE] == (char)i;
    result("anonymous memory is zeroed and writable", ok);

    int pid = fork();
    if (pid == 0) {
        a[0] = 99;
        exit(a[0] == 99 ? 0 : 1);
    }
    int code = -1;
    waitpid(pid, &code, 0);
    result("a private mapping is copied on fork", code == 0 && a[0] == 0);

    char *s = mmap(0, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    pid = fork();
    if (pid == 0) {
        strcpy(s, "written by the child");
        exit(0);
    }
    waitpid(pid, &code, 0);
    result("a shared mapping is shared with a child", s != MAP_FAILED && strcmp(s, "written by the child") == 0);

    char *t = mmap(0, 3 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    t[0] = 'x';
    t[2 * PAGE] = 'z';
    munmap(t + PAGE, PAGE);
    result("munmap of the middle page keeps the others",
           t[0] == 'x' && t[2 * PAGE] == 'z' && child_faults(touch_read, t + PAGE));
    munmap(t, 3 * PAGE);
    result("an unmapped page faults", child_faults(touch_read, t));

    mprotect(a, PAGE, PROT_READ);
    result("mprotect read-only stops writes", child_faults(touch_write, a) && a[PAGE] == 1);
    int fd = open("/etc/motd", O_READ);
    int64_t n = read(fd, a, 10);
    close(fd);
    result("read() into a read-only mapping gives EFAULT", n < 0 && errno == EFAULT);
    mprotect(a, PAGE, PROT_NONE);
    result("PROT_NONE stops reads", child_faults(touch_read, a));
    mprotect(a, PAGE, PROT_READ | PROT_WRITE);
    a[0] = 5;
    result("mprotect can give write access back", a[0] == 5);

    unsigned char *code_page = mmap(0, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    code_page[0] = 0xC3;
    result("code in a mapping without PROT_EXEC does not run", child_faults(run_code, code_page));
    mprotect(code_page, PAGE, PROT_READ | PROT_EXEC);
    result("code runs after mprotect PROT_EXEC", !child_faults(run_code, code_page));

    char *fixed = mmap((void *)0x200000000000UL, PAGE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    result("MAP_FIXED maps at the given address", fixed == (char *)0x200000000000UL);

    char *big = mmap(0, 64 * 1024 * 1024, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    uint64_t before = free_kb();
    for (int i = 0; big != MAP_FAILED && i < 64; i++)
        big[(uint64_t)i * 1024 * 1024] = 1;
    uint64_t used = before - free_kb();
    result("a 64 MB mapping uses memory only for touched pages", big != MAP_FAILED && used < 1024);
    munmap(big, 64 * 1024 * 1024);

    result("mmap of a file is refused with ENODEV",
           mmap(0, PAGE, PROT_READ, MAP_PRIVATE, 3, 0) == MAP_FAILED && errno == ENODEV);
    result("mmap of zero bytes is refused", mmap(0, 0, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED && errno == EINVAL);
    result("munmap of an unaligned address is refused", munmap(a + 1, PAGE) < 0 && errno == EINVAL);
    result("mprotect on memory that is not mapped is refused",
           mprotect((void *)0x300000000000UL, PAGE, PROT_READ) < 0 && errno == ENOMEM);

    puts(failed ? "mmtest: FAILED" : "mmtest: ok");
    return failed;
}
