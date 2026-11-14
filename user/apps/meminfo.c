#include <libc.h>

int main(void) {
    struct mem_info m;
    if (meminfo(&m) < 0) {
        perror("meminfo");
        return 1;
    }
    puts("x86_64-os Memory Manager\n");
    printf("Total RAM:      %lu MB\n", m.total_kb / 1024);
    printf("Kernel Memory:  %lu MB\n", m.kernel_kb / 1024);
    printf("Free Memory:    %lu MB\n", m.free_kb / 1024);
    printf("Used Memory:    %lu MB\n", m.used_kb / 1024);
    printf("User Memory:    %lu KB\n", m.user_kb);
    printf("Kernel Heap:    %lu KB\n", m.heap_kb);
    printf("Page Size:      %lu bytes\n", m.page_size);
    printf("Page faults:    %lu demand-paged, %lu copy-on-write copies\n\n", m.page_faults, m.cow_copies);
    puts("Paging: Enabled");
    puts("Virtual Memory: Active");
    puts("Heap Allocator: Ready");
    return 0;
}
