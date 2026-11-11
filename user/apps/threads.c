#include <libc.h>

#define THREADS 4
#define ROUNDS 20000

static volatile int counter;
static int lock;

static int worker(void *arg) {
    int id = (int)(uint64_t)arg;
    for (int i = 0; i < ROUNDS; i++) {
        mutex_lock(lock);
        int v = counter;
        if (i % 1000 == 0)
            yield();
        counter = v + 1;
        mutex_unlock(lock);
    }
    return 100 + id;
}

static int spin(void *arg) {
    (void)arg;
    volatile uint64_t x = 0;
    while (x != (uint64_t)-1)
        x++;
    return 0;
}

static int crash(void *arg) {
    (void)arg;
    sleep_ms(200);
    *(volatile int *)0 = 1;
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "spin") == 0) {
        for (int i = 0; i < 3; i++)
            thread_create(spin, 0);
        for (;;)
            sleep_ms(1000);
    }
    if (argc > 1 && strcmp(argv[1], "crash") == 0) {
        thread_create(spin, 0);
        thread_create(crash, 0);
        for (;;)
            sleep_ms(1000);
    }
    lock = mutex_create();
    int tids[THREADS];
    uint64_t start = uptime_ms();
    for (int i = 0; i < THREADS; i++) {
        tids[i] = thread_create(worker, (void *)(uint64_t)i);
        if (tids[i] < 0) {
            perror("thread_create");
            return 1;
        }
    }
    struct proc_info list[64];
    int n = ps(list, 64), mine = 0;
    for (int i = 0; i < n; i++)
        if (list[i].pid == getpid())
            mine = list[i].threads;
    int codes = 0;
    for (int i = 0; i < THREADS; i++)
        codes += thread_join(tids[i]) == 100 + i;
    printf("threads: %d threads in this process, counter %d (expected %d), %lu ms\n",
           mine, counter, THREADS * ROUNDS, uptime_ms() - start);
    int ok = mine == THREADS + 1 && counter == THREADS * ROUNDS && codes == THREADS;
    printf("threads: %s\n", ok ? "ok" : "FAILED");
    mutex_destroy(lock);
    return ok ? 0 : 1;
}
