#include <libc.h>

static int passed, total;

static void check(const char *name, int ok) {
    total++;
    passed += ok;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
}

static int child_status(void (*fn)(void)) {
    int pid = fork();
    if (pid == 0) {
        fn();
        exit(0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return status;
}

static void read_null(void) {
    volatile int *p = 0;
    printf("%d\n", *p);
}

static void write_kernel(void) {
    *(volatile uint64_t *)0xFFFFFFFF80000000ULL = 1;
}

static void past_heap(void) {
    char *end = sbrk(0);
    end[64 * 4096] = 1;
}

int main(void) {
    uint64_t start = free_kb();

    int ok = 1;
    char *blocks[200];
    for (int round = 0; round < 5; round++) {
        for (int i = 0; i < 200; i++) {
            int size = 16 + (i * 37 + round * 101) % 3000;
            blocks[i] = malloc(size);
            if (!blocks[i]) {
                ok = 0;
                break;
            }
            memset(blocks[i], i & 0xFF, size);
        }
        for (int i = 0; ok && i < 200; i++) {
            int size = 16 + (i * 37 + round * 101) % 3000;
            for (int j = 0; j < size; j++)
                if ((unsigned char)blocks[i][j] != (i & 0xFF))
                    ok = 0;
        }
        for (int i = 0; i < 200; i++)
            free(blocks[i]);
    }
    check("allocate and free 1000 blocks, contents intact", ok);

    uint64_t before = 0;
    for (int i = 0; i < 35; i++) {
        if (i == 5)
            before = free_kb();
        int pid = fork();
        if (pid == 0) {
            char *p = malloc(64 * 1024);
            memset(p, 1, 64 * 1024);
            exit(0);
        }
        wait(pid);
    }
    uint64_t after = free_kb();
    printf("      free memory before %lu KB, after %lu KB\n", before, after);
    check("no memory leak after 30 processes allocate 64 KB each", after + 16 >= before);

    uint64_t f0 = free_kb();
    char *area = sbrk(256 * 1024);
    uint64_t f1 = free_kb();
    for (int i = 0; i < 256 * 1024; i += 4096)
        area[i] = (char)i;
    uint64_t f2 = free_kb();
    printf("      sbrk(256 KB): free %lu KB -> %lu KB after sbrk -> %lu KB after touching\n", f0, f1, f2);
    check("pages are allocated on first touch (demand paging)", f1 == f0 && f0 - f2 >= 252);

    int st = child_status(read_null);
    check("invalid access to address 0 kills only that process", st == -142);

    st = child_status(write_kernel);
    check("user write to kernel memory is a page fault", st == -142);

    st = child_status(past_heap);
    check("access past the heap end is a page fault", st == -142);

    char *big = sbrk(4 * 1024 * 1024);
    for (int i = 0; i < 4 * 1024 * 1024; i += 4096)
        big[i] = 'P';
    struct mem_info m0, m1;
    meminfo(&m0);
    int child = fork();
    if (child == 0) {
        struct mem_info c0, c1;
        meminfo(&c0);
        for (int i = 0; i < 64 * 4096; i += 4096)
            big[i] = 'C';
        meminfo(&c1);
        uint64_t copies = c1.cow_copies - c0.cow_copies;
        exit(copies >= 64 && copies < 80 && big[0] == 'C' ? 7 : 1);
    }
    uint64_t after_fork = free_kb();
    int cst = wait(child);
    meminfo(&m1);
    printf("      fork with 4 MB of heap used %lu KB; the child copied %lu pages on write\n",
           m0.free_kb > after_fork ? m0.free_kb - after_fork : 0, m1.cow_copies - m0.cow_copies);
    check("fork shares pages instead of copying them (copy-on-write)", m0.free_kb - after_fork < 1024);
    check("a write after fork copies only that page, the parent keeps its data", cst == 7 && big[0] == 'P');

    check("huge allocation fails cleanly", malloc((size_t)1 << 40) == 0);
    check("sbrk refuses a 1 TB request", sbrk((int64_t)1 << 40) == (void *)-1);

    (void)start;
    printf("memtest: %d/%d passed\n", passed, total);
    return passed == total ? 0 : 1;
}
