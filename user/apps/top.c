#include <libc.h>

#define MAX 64

int main(int argc, char **argv) {
    int rounds = 3;
    if (argc > 2 && strcmp(argv[1], "-n") == 0)
        rounds = atoi(argv[2]);
    struct proc_info before[MAX], after[MAX];
    struct sched_info s0, s1;
    for (int r = 0; r < rounds; r++) {
        int n0 = ps(before, MAX);
        schedinfo(&s0);
        sleep_ms(1000);
        int n1 = ps(after, MAX);
        schedinfo(&s1);
        uint64_t ticks = s1.total_ticks - s0.total_ticks;
        uint64_t idle = s1.idle_ticks - s0.idle_ticks;
        struct mem_info m;
        meminfo(&m);
        write(1, "\f", 1);
        puts("x86_64-os Task Manager\n");
        printf("%-5s %-13s %-11s %5s %8s\n", "PID", "PROCESS", "STATE", "CPU", "MEM");
        int running = 0;
        for (int i = n1 - 1; i >= 0; i--) {
            uint64_t prev = 0;
            for (int j = 0; j < n0; j++)
                if (before[j].pid == after[i].pid)
                    prev = before[j].cpu_ms;
            uint64_t pct = ticks ? (after[i].cpu_ms - prev) * 100 / ticks : 0;
            if (after[i].state != PROC_TERMINATED)
                running++;
            printf("%-5d %-13s %-11s %4lu%% %5lu KB\n", after[i].pid, after[i].name,
                   state_name(after[i].state), pct, after[i].mem_kb);
        }
        uint64_t cpu = ticks ? (ticks - idle) * 100 / ticks : 0;
        printf("\nRunning Processes: %d\n", running);
        printf("CPU Usage: %lu%%   Memory: %lu / %lu MB used\n", cpu, m.used_kb / 1024, m.total_kb / 1024);
        printf("Scheduler: %s\nTime Quantum: %lu ms\n", s1.policy_name, s1.quantum_ms);
    }
    return 0;
}
