#include <libc.h>

static const char *const logo[] = {
    "        *        ",
    "       ***       ",
    "  *   *****   *  ",
    "   ***********   ",
    "    *********    ",
    "  *************  ",
    "    *********    ",
    "   ***********   ",
    "  *   *****   *  ",
    "       ***       ",
    "        *        ",
};

int main(void) {
    struct sys_info si;
    if (sysinfo(&si) < 0) {
        puts("fetch: cannot read system information");
        return 1;
    }
    char lines[11][80];
    char user[32];
    struct passwd pw;
    strcpy(user, getpwuid(getuid(), &pw) == 0 ? pw.name : "user");
    uint64_t up = si.uptime_ms / 1000;
    snprintf(lines[0], 80, "%s@x86_64-os", user);
    snprintf(lines[1], 80, "-------------------");
    snprintf(lines[2], 80, "OS:       %s %s", si.os_name, si.version);
    snprintf(lines[3], 80, "Kernel:   x86_64-os %s", si.version);
    snprintf(lines[4], 80, "Boot:     %s", si.boot_mode);
    snprintf(lines[5], 80, "Uptime:   %lu h %lu min %lu s", up / 3600, up / 60 % 60, up % 60);
    snprintf(lines[6], 80, "CPU:      %s", si.cpu);
    snprintf(lines[7], 80, "Memory:   %lu MB / %lu MB", (si.total_kb - si.free_kb) / 1024, si.total_kb / 1024);
    snprintf(lines[8], 80, "Disk:     %lu MB free of %lu MB", si.disk_free_kb / 1024, si.disk_total_kb / 1024);
    snprintf(lines[9], 80, "Processes: %lu", si.processes);
    snprintf(lines[10], 80, "Shell:    /bin/shell");
    for (int i = 0; i < 11; i++)
        printf("%s  %s\n", logo[i], lines[i]);
    return 0;
}
