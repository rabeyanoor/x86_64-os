#include <libc.h>

#define PAGE 4096
#define ROUNDS 20000

static int failed;
static lock_t lock;
static volatile int counter;
static volatile int flag;

static void result(const char *name, int ok) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        failed = 1;
}

static int adder(void *arg) {
    (void)arg;
    for (int i = 0; i < ROUNDS; i++) {
        lock_acquire(&lock);
        int v = counter;
        if (i % 1000 == 0)
            yield();
        counter = v + 1;
        lock_release(&lock);
    }
    return 0;
}

static int waiter(void *arg) {
    (void)arg;
    while (flag == 0)
        futex_wait(&flag, 0, 0);
    return flag;
}

int main(void) {
    errno = 0;
    int r = futex_wait(&flag, 1, 0);
    result("futex: wait returns EAGAIN when the value differs", r == -1 && errno == EAGAIN);

    uint64_t start = uptime_ms();
    r = futex_wait(&flag, 0, 50);
    uint64_t took = uptime_ms() - start;
    result("futex: wait with a timeout returns ETIMEDOUT", r == -1 && errno == ETIMEDOUT && took >= 40);

    result("futex: wake with no waiters wakes nobody", futex_wake(&flag, 1) == 0);

    int tid = thread_create(waiter, 0);
    sleep_ms(30);
    flag = 7;
    int woken = futex_wake(&flag, 1);
    result("futex: wake releases a waiting thread", woken == 1 && thread_join(tid) == 7);

    int tids[4];
    for (int i = 0; i < 4; i++)
        tids[i] = thread_create(adder, 0);
    for (int i = 0; i < 4; i++)
        thread_join(tids[i]);
    result("futex: a futex lock keeps a counter exact across 4 threads", counter == 4 * ROUNDS && lock == 0);

    volatile int *shared = mmap(0, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    shared[0] = 0;
    int pid = fork();
    if (pid == 0) {
        while (shared[0] == 0)
            futex_wait(&shared[0], 0, 2000);
        exit(shared[0] == 5 ? 0 : 1);
    }
    sleep_ms(30);
    shared[0] = 5;
    int n = futex_wake(&shared[0], 1);
    int code = -1;
    waitpid(pid, &code, 0);
    result("futex: wake works across processes on shared memory", n == 1 && code == 0);

    printf("futextest: %s\n", failed ? "FAILED" : "all passed");
    return failed;
}
