#include <libc.h>

int main(void);

struct ehdr {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} __attribute__((packed));

struct phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
} __attribute__((packed));

static int run_bad_elf(uint64_t entry, uint64_t phoff, uint64_t offset, uint64_t vaddr, uint64_t filesz, uint64_t memsz) {
    uint8_t image[256];
    memset(image, 0, sizeof image);
    struct ehdr *h = (struct ehdr *)image;
    memcpy(h->ident, "\x7f" "ELF", 4);
    h->ident[4] = 2;
    h->ident[5] = 1;
    h->type = 2;
    h->machine = 0x3E;
    h->entry = entry;
    h->phoff = phoff;
    h->phentsize = sizeof(struct phdr);
    h->phnum = 1;
    struct phdr *ph = (struct phdr *)(image + 64);
    ph->type = 1;
    ph->flags = 5;
    ph->offset = offset;
    ph->vaddr = vaddr;
    ph->filesz = filesz;
    ph->memsz = memsz;
    int fd = open("/tmp/bad.elf", O_CREATE | O_TRUNC);
    if (fd < 0)
        return 0;
    write(fd, image, sizeof image);
    close(fd);
    chmod("/tmp/bad.elf", 0755);
    char *argv[] = { "bad", 0 };
    int pid = exec("/tmp/bad.elf", argv);
    int refused = pid < 0 && errno == ENOEXEC;
    if (pid > 0)
        wait(pid);
    unlink("/tmp/bad.elf");
    return refused;
}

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
        int fd = open("/etc/config", O_WRITE);
        check("user cannot write /etc/config", fd < 0 && errno == EACCES);
        if (fd >= 0)
            close(fd);
        check("user cannot delete /bin/ls", unlink("/bin/ls") < 0 && errno == EACCES);
        check("user cannot kill init", kill(1, SIGKILL) < 0 && errno == EPERM);
        check("user cannot become root", setuid(UID_ROOT) < 0 && errno == EPERM);
        check("user cannot raise its own priority", setpriority(getpid(), 0) < 0 && errno == EPERM);
    }
    check("ELF with a program header offset that overflows is refused",
          run_bad_elf(0x400000, 0xFFFFFFFFFFFFFFF0ULL, 0, 0x400000, 16, 16));
    check("ELF with a segment offset that overflows is refused",
          run_bad_elf(0x400000, 64, 0xFFFFFFFFFFFFFF00ULL, 0x400000, 0x200, 0x200));
    check("ELF that maps kernel addresses is refused",
          run_bad_elf(0x400000, 64, 0, 0x00007FFFFFFFF000ULL, 16, 0x8000000000000000ULL));
    check("ELF that maps page 0 is refused", run_bad_elf(0x10, 64, 0, 0, 16, 16));
    check("ELF with an entry point in the kernel is refused",
          run_bad_elf(0xFFFFFFFF80000000ULL, 64, 0, 0x400000, 16, 16));
    printf("sectest: %d/%d passed\n", passed, total);
    return passed == total ? 0 : 1;
}
