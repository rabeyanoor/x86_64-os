#include <libc.h>

int main(void) {
    printf("Welcome to MiniOS!\n\n");
    for (;;) {
        char *argv[] = { "shell", 0 };
        int pid = exec("/bin/shell", argv);
        if (pid < 0) {
            printf("init: cannot start /bin/shell\n");
            sleep_ms(1000);
            continue;
        }
        wait(pid);
        printf("init: shell exited, starting a new one\n");
    }
}
