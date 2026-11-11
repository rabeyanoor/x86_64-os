#include "../lib/libc.h"

static void cpu_name(char *out) {
    uint32_t r[3];
    uint32_t a;
    asm volatile ("cpuid" : "=a"(a), "=b"(r[0]), "=d"(r[1]), "=c"(r[2]) : "a"(0));
    memcpy(out, r, 12);
    out[12] = 0;
}

int main(void) {
    struct sys_info s;
    if (sysinfo(&s) < 0)
        return 1;
    char cpu[13];
    cpu_name(cpu);
    uint64_t up = s.uptime_ms / 1000;
    printf("OS Name:        x86_64-os\n");
    printf("Architecture:   x86_64\n");
    printf("Kernel Version: %s\n", s.version);
    printf("Boot:           Limine (BIOS or UEFI)\n");
    printf("CPU:            %s\n", cpu);
    printf("Memory:         %lu MB\n", s.total_kb / 1024);
    printf("Uptime:         %lu:%02lu:%02lu\n", up / 3600, up / 60 % 60, up % 60);
    printf("Processes:      %lu\n", s.processes);
    return 0;
}
