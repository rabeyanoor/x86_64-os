#include <libc.h>

static int start_shell(void) {
    int pid = fork();
    if (pid == 0) {
        setuid(UID_USER);
        chdir("/home/user");
        char *argv[] = { "shell", 0 };
        execve("/bin/shell", argv);
        printf("init: cannot start /bin/shell: %s\n", strerror(errno));
        exit(1);
    }
    return pid;
}

int main(void) {
    printf("Welcome to MiniOS!\n\n");
    int shell = start_shell();
    for (;;) {
        int status;
        int pid = waitpid(-1, &status, 0);
        if (pid < 0) {
            sleep_ms(100);
            continue;
        }
        if (pid == shell) {
            printf("init: shell exited, starting a new one\n");
            sleep_ms(200);
            shell = start_shell();
        }
    }
}
