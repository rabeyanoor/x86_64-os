#include "../lib/libc.h"

int main(void) {
    struct sys_info s;
    if (sysinfo(&s) < 0)
        return 1;
    printf("Scheduler:        Round Robin (preemptive)\n");
    printf("Time quantum:     %lu ms\n", s.quantum_ms);
    printf("Timer:            PIT, 100 Hz\n");
    printf("Threads:          %lu\n", s.threads);
    printf("Processes:        %lu\n", s.processes);
    printf("Context switches: %lu\n", s.switches);
    return 0;
}
