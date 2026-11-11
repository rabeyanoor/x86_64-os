#include <libc.h>

static const char *names[] = { "fcfs", "sjf", "priority", "rr", "mlfq" };

int main(int argc, char **argv) {
    struct sched_info s;
    if (argc < 2) {
        schedinfo(&s);
        printf("Scheduler: %s, quantum %lu ms\n", s.policy_name, s.quantum_ms);
        puts("usage: sched <fcfs|sjf|priority|rr|mlfq> [quantum ms]");
        return 0;
    }
    int policy = -1;
    for (int i = 0; i < 5; i++)
        if (strcmp(argv[1], names[i]) == 0)
            policy = i;
    if (policy < 0) {
        printf("sched: unknown policy %s\n", argv[1]);
        return 1;
    }
    uint64_t q = argc > 2 ? (uint64_t)atoi(argv[2]) : 0;
    if (schedset(policy, q) < 0) {
        perror("sched");
        return 1;
    }
    schedinfo(&s);
    printf("Scheduler: %s, quantum %lu ms\n", s.policy_name, s.quantum_ms);
    return 0;
}
