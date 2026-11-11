#include <libc.h>

int main(void);

static int passed, total;

static void check(const char *name, int ok) {
    total++;
    passed += ok;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
}

static int run(void (*fn)(void)) {
    int pid = fork();
    if (pid == 0) {
        fn();
        exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return status;
}

static void do_cli(void) { asm volatile ("cli"); }
static void do_hlt(void) { asm volatile ("hlt"); }
static void do_io(void) { asm volatile ("outb %%al, $0x80" : : "a"(0)); }
static void do_cr3(void) { uint64_t v; asm volatile ("mov %%cr3, %0" : "=r"(v)); }
static void read_kernel(void) { printf("%lx\n", *(volatile uint64_t *)0xFFFFFFFF80001000ULL); }
static void write_text(void) { *(volatile uint8_t *)(uint64_t)main = 0xC3; }

static void exec_stack(void) {
    volatile uint8_t code[16] = { 0xC3 };
    ((void (*)(void))(uint64_t)code)();
}

static void smash(void) {
    char buf[16];
    volatile char *p = buf;
    for (int i = 0; i < 64; i++)
        p[i] = 'A';
}

int main(void) {
    check("cli in user mode is blocked", run(do_cli) == -128 - 13);
    check("hlt in user mode is blocked", run(do_hlt) == -128 - 13);
    check("port I/O in user mode is blocked", run(do_io) == -128 - 13);
    check("reading CR3 in user mode is blocked", run(do_cr3) == -128 - 13);
    check("reading kernel memory is blocked", run(read_kernel) == -142);
    check("writing to the program's own code is blocked", run(write_text) == -142);
    check("running code from the stack is blocked (NX)", run(exec_stack) == -142);
    check("stack smashing is detected", run(smash) == 134);

    check("invalid system call number returns ENOSYS",
          syscall6(9999, 0, 0, 0, 0, 0) == -ENOSYS);
    check("kernel pointer passed to write() is rejected",
          syscall6(SYS_WRITE, 1, 0xFFFFFFFF80000000ULL, 16, 0, 0) == -EFAULT);
    check("unmapped pointer passed to read() is rejected",
          syscall6(SYS_READ, 0, 0x0000500000000000ULL, 16, 0, 0) == -EFAULT);
    check("read() into read-only code is rejected",
          syscall6(SYS_READ, 0, (uint64_t)main, 16, 0, 0) == -EFAULT);
    check("bad path pointer in open() is rejected",
          syscall6(SYS_OPEN, 0x10, 0, 0, 0, 0) == -EFAULT);

    if (getuid() != UID_ROOT) {
        check("user cannot write /etc/config", open("/etc/config", O_WRITE) < 0 && errno == EACCES);
        check("user cannot delete /bin/ls", unlink("/bin/ls") < 0 && errno == EACCES);
        check("user cannot kill init", kill(1) < 0 && errno == EPERM);
        check("user cannot become root", setuid(UID_ROOT) < 0 && errno == EPERM);
        check("user cannot raise its own priority", setpriority(getpid(), 0) < 0 && errno == EPERM);
    }
    printf("sectest: %d/%d passed\n", passed, total);
    return passed == total ? 0 : 1;
}
