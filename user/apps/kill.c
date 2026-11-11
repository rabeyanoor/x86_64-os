#include <libc.h>

int main(int argc, char **argv) {
    if (argc < 2) {
        puts("usage: kill <pid>");
        return 1;
    }
    int pid = atoi(argv[1]);
    if (pid == getpid()) {
        puts("kill: refusing to kill itself");
        return 1;
    }
    if (kill(pid) < 0) {
        printf("kill: %d: %s\n", pid, strerror(errno));
        return 1;
    }
    printf("kill: process %d terminated\n", pid);
    return 0;
}
