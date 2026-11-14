#include <libc.h>

int main(void) {
    struct sched_info s;
    if (schedinfo(&s) < 0) {
        perror("schedinfo");
        return 1;
    }
    uint64_t busy = s.total_ticks - s.idle_ticks;
    uint64_t util = s.total_ticks ? busy * 1000 / s.total_ticks : 0;
    puts("x86_64-os Scheduler\n");
    printf("Scheduler:          %s\n", s.policy_name);
    printf("Time Quantum:       %lu ms\n", s.quantum_ms);
    printf("Threads:            %lu\n", s.threads);
    printf("Context switches:   %lu\n", s.switches);
    printf("CPU Utilization:    %lu.%lu%%\n", util / 10, util % 10);
    printf("Completed processes: %lu\n", s.completed);
    printf("Average Waiting Time:    %lu ms\n", s.avg_wait_ms);
    printf("Average Turnaround Time: %lu ms\n", s.avg_turnaround_ms);
    printf("Average Response Time:   %lu ms\n", s.avg_response_ms);
    puts("\nPolicies: fcfs, sjf, priority, rr, mlfq (change with: sched <policy> [quantum ms])");
    return 0;
}
