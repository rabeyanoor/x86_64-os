#include <libc.h>

static int passed, total;

static void check(const char *name, int ok) {
    total++;
    passed += ok;
    printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
}

static struct proc_info *find(struct proc_info *list, int n, int pid) {
    for (int i = 0; i < n; i++)
        if (list[i].pid == pid)
            return &list[i];
    return 0;
}

static uint64_t cpu_of(int pid) {
    struct proc_info list[64];
    int n = ps(list, 64);
    struct proc_info *p = find(list, n, pid);
    return p ? p->cpu_ms : 0;
}

static int spinner(int cpu_ms) {
    int pid = fork();
    if (pid == 0) {
        volatile uint64_t x = 0;
        while (cpu_of(getpid()) < (uint64_t)cpu_ms)
            for (int i = 0; i < 20000; i++)
                x++;
        exit((int)(x & 0));
    }
    return pid;
}

static int state_of(int pid) {
    struct proc_info list[64];
    int n = ps(list, 64);
    struct proc_info *p = find(list, n, pid);
    return p ? p->state : -1;
}

static void stop(int *pids, int n) {
    for (int i = 0; i < n; i++) {
        kill(pids[i], SIGKILL);
        wait(pids[i]);
    }
}

int main(void) {
    struct sched_info s0, s1;
    schedinfo(&s0);
    int old_policy = s0.policy;
    uint64_t old_q = s0.quantum_ms;

    schedset(SCHED_RR, 10);
    int pids[3];
    for (int i = 0; i < 3; i++)
        pids[i] = spinner(100000);
    sleep_ms(900);
    uint64_t c[3], lo = ~0ULL, hi = 0;
    for (int i = 0; i < 3; i++) {
        c[i] = cpu_of(pids[i]);
        if (c[i] < lo) lo = c[i];
        if (c[i] > hi) hi = c[i];
    }
    schedinfo(&s1);
    printf("      round robin CPU time: %lu, %lu, %lu ms\n", c[0], c[1], c[2]);
    check("round robin shares the CPU fairly (max/min < 1.5)", lo > 50 && hi * 2 < lo * 3);
    check("timer interrupts cause context switches", s1.switches - s0.switches > 60);
    int st = state_of(pids[0]);
    check("a CPU-bound process is READY or RUNNING", st == PROC_READY || st == PROC_RUNNING);
    stop(pids, 3);

    int sleeper = fork();
    if (sleeper == 0) {
        sleep_ms(400);
        exit(5);
    }
    sleep_ms(100);
    check("a sleeping process is BLOCKED", state_of(sleeper) == PROC_SLEEPING || state_of(sleeper) == PROC_BLOCKED);
    sleep_ms(500);
    check("an exited process stays TERMINATED until its parent waits", state_of(sleeper) == PROC_TERMINATED);
    check("wait returns the exit code", wait(sleeper) == 5);
    check("after wait the process is gone", state_of(sleeper) == -1);

    schedset(SCHED_PRIORITY, 10);
    int high = spinner(100000), low = spinner(100000);
    setpriority(high, 3);
    setpriority(low, 6);
    sleep_ms(600);
    uint64_t ch = cpu_of(high), cl = cpu_of(low);
    printf("      priority CPU time: high %lu ms, low %lu ms\n", ch, cl);
    check("priority scheduling favours the higher priority", ch > cl * 3);
    int pair[2] = { high, low };
    stop(pair, 2);

    schedset(SCHED_FCFS, 10);
    int first = spinner(300), second = spinner(300);
    uint64_t t_sleep = uptime_ms();
    sleep_ms(50);
    uint64_t late = uptime_ms() - t_sleep;
    uint64_t c1 = cpu_of(first), c2 = cpu_of(second);
    printf("      FCFS: a 50 ms sleep returned after %lu ms; CPU first %lu ms, second %lu ms\n", late, c1, c2);
    check("FCFS runs each job to completion without preemption", late >= 580 && c1 >= 300 && c2 >= 300);
    wait(first);
    wait(second);

    schedset(SCHED_MLFQ, 10);
    int hog = spinner(100000);
    sleep_ms(300);
    uint64_t t0 = uptime_ms();
    for (int i = 0; i < 20; i++)
        sleep_ms(5);
    uint64_t took = uptime_ms() - t0;
    printf("      MLFQ: 20 short sleeps next to a CPU hog took %lu ms\n", took);
    check("MLFQ keeps interactive work responsive", took < 400);
    stop(&hog, 1);

    schedset(SCHED_SJF, 10);
    int a = spinner(50), b = spinner(50);
    wait(a);
    wait(b);
    struct sched_info s2;
    schedinfo(&s2);
    check("SJF policy runs jobs to completion and records metrics", s2.completed >= 2);

    schedset(old_policy, old_q);
    printf("schedtest: %d/%d passed\n", passed, total);
    return passed == total ? 0 : 1;
}
