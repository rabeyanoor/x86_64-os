#include "../lib/libc.h"

int main(void) {
    puts("crash: writing to address 0x10 ...");
    int *volatile target = (int *)0x10;
    *target = 1;
    puts("crash: still alive?");
    return 0;
}
