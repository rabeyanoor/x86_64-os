#include <libc.h>

int main(void) {
    struct proc_info list[64];
    int n = ps(list, 64);
    if (n < 0) {
        perror("ps");
        return 1;
    }
    printf("%-5s %-5s %-5s %-5s %-13s %-11s %-9s %-5s %-8s %s\n",
           "PID", "PPID", "PGID", "SID", "NAME", "STATE", "PRIORITY", "USER", "CPU", "MEM");
    for (int i = n - 1; i >= 0; i--) {
        struct proc_info *p = &list[i];
        char cpu[16];
        snprintf(cpu, sizeof cpu, "%lu ms", p->cpu_ms);
        printf("%-5d %-5d %-5d %-5d %-13s %-11s %-9d %-5s %-8s %lu KB\n", p->pid, p->ppid, p->pgid, p->sid, p->name,
               state_name(p->state), p->priority, user_name(p->uid), cpu, p->mem_kb);
    }
    return 0;
}
