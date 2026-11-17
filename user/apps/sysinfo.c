#include <libc.h>

int main(void) {
    struct sys_info s;
    if (sysinfo(&s) < 0) {
        perror("sysinfo");
        return 1;
    }
    uint64_t up = s.uptime_ms / 1000;
    printf("OS Name: %s\n", s.os_name);
    printf("Architecture: x86_64\n");
    printf("Kernel Version: %s\n", s.version);
    printf("Boot Mode: %s\n", s.boot_mode);
    printf("Boot Options: %s\n", s.boot_options[0] ? s.boot_options : "(default)");
    printf("CPU: %s\n", s.cpu);
    printf("CPU Cores: %lu\n", s.cpus);
    printf("Memory: %lu MB\n", s.total_kb / 1024);
    printf("Uptime: %lu:%02lu:%02lu\n", up / 3600, up / 60 % 60, up % 60);
    printf("Processes: %lu\n", s.processes);
    if (s.disk_total_kb)
        printf("Disk: %lu MB FAT32 at /disk\n", s.disk_total_kb / 1024);
    return 0;
}
