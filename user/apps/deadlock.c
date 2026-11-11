#include <libc.h>

static int a, b;
static volatile int result[2];

static int left(void *arg) {
    (void)arg;
    mutex_lock(a);
    sleep_ms(100);
    int r = mutex_lock(b);
    result[0] = r < 0 ? errno : 0;
    if (r == 0)
        mutex_unlock(b);
    mutex_unlock(a);
    return 0;
}

static int right(void *arg) {
    (void)arg;
    mutex_lock(b);
    sleep_ms(100);
    int r = mutex_lock(a);
    result[1] = r < 0 ? errno : 0;
    if (r == 0)
        mutex_unlock(a);
    mutex_unlock(b);
    return 0;
}

int main(void) {
    a = mutex_create();
    b = mutex_create();
    puts("Thread 1 locks A then B, thread 2 locks B then A.");
    int t1 = thread_create(left, 0), t2 = thread_create(right, 0);
    thread_join(t1);
    thread_join(t2);
    for (int i = 0; i < 2; i++)
        printf("thread %d: second lock %s\n", i + 1, result[i] ? strerror(result[i]) : "acquired");
    int detected = (result[0] == EDEADLK) + (result[1] == EDEADLK);
    printf("deadlock: %s\n", detected == 1 ? "detected and avoided, both threads finished" : "NOT handled");
    int self = mutex_create();
    mutex_lock(self);
    int again = mutex_lock(self);
    printf("deadlock: locking a held mutex again %s\n", again < 0 && errno == EDEADLK ? "is refused" : "was NOT refused");
    return detected == 1 && again < 0 ? 0 : 1;
}
