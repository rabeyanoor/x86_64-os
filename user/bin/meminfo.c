#include "../lib/libc.h"

int main(void) {
    struct sys_info s;
    if (sysinfo(&s) < 0)
        return 1;
    uint64_t used = s.total_kb - s.free_kb;
    printf("Total RAM:     %lu MB\n", s.total_kb / 1024);
    printf("Used memory:   %lu MB\n", used / 1024);
    printf("Free memory:   %lu MB\n", s.free_kb / 1024);
    printf("Kernel heap:   %lu KB\n", s.heap_kb);
    printf("Files (ramfs): %lu KB\n", s.fs_kb);
    puts("Paging:        enabled (4-level)");
    puts("Heap allocator: ready");
    return 0;
}
