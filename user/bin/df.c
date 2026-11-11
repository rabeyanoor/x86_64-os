#include "../lib/libc.h"

int main(void) {
    struct sys_info info;
    if (sysinfo(&info)) {
        printf("df: sysinfo failed\n");
        return 1;
    }
    printf("%-8s %-7s %10s %10s %10s\n", "MOUNT", "TYPE", "SIZE KB", "USED KB", "FREE KB");
    printf("%-8s %-7s %10s %10lu %10s\n", "/", "ramfs", "-", info.fs_kb, "-");
    if (info.disk_total_kb)
        printf("%-8s %-7s %10lu %10lu %10lu\n", "/disk", "fat32", info.disk_total_kb,
               info.disk_total_kb - info.disk_free_kb, info.disk_free_kb);
    else
        printf("/disk is not mounted: no virtio disk attached\n");
    return 0;
}
