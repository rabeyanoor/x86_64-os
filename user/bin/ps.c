#include "../lib/libc.h"

static const char *state_name(int s) {
    static const char *names[] = { "READY", "RUNNING", "SLEEPING", "BLOCKED", "TERMINATED" };
    return s >= 0 && s < 5 ? names[s] : "?";
}

int main(void) {
    struct proc_info list[32];
    int n = ps(list, 32);
    printf("%-5s %-5s %-12s %-10s %-9s %s\n", "PID", "PPID", "NAME", "STATE", "PRIORITY", "CPU");
    for (int i = n - 1; i >= 0; i--)
        printf("%-5d %-5d %-12s %-10s %-9d %lu ms\n", list[i].pid, list[i].ppid, list[i].name,
               state_name(list[i].state), list[i].priority, list[i].cpu_ms);
    return 0;
}
