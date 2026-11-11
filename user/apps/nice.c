#include <libc.h>

int main(int argc, char **argv) {
    if (argc != 3) {
        puts("usage: nice <pid> <priority 0-7, 0 is highest>");
        return 1;
    }
    if (setpriority(atoi(argv[1]), atoi(argv[2])) < 0) {
        perror("nice");
        return 1;
    }
    return 0;
}
