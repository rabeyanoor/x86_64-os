#include <libc.h>

static void config_value(const char *key, char *out, int size) {
    out[0] = 0;
    int fd = open("/etc/config", O_READ);
    if (fd < 0)
        return;
    struct reader r;
    reader_init(&r, fd);
    char line[128];
    int len = strlen(key);
    while (read_line(&r, line, sizeof line) > 0)
        if (strncmp(line, key, len) == 0 && line[len] == '=')
            snprintf(out, size, "%s", line + len + 1);
    close(fd);
}

static int start_session_process(void) {
    char name[NAME_MAX_LEN];
    config_value("autologin", name, sizeof name);
    int pid = fork();
    if (pid != 0)
        return pid;
    struct passwd pw;
    if (name[0] && getpwnam(name, &pw) == 0) {
        start_session(&pw);
        printf("init: cannot start a session for %s: %s\n", name, strerror(errno));
    } else {
        char *argv[] = { "login", 0 };
        execve("/bin/login", argv);
        printf("init: cannot start /bin/login: %s\n", strerror(errno));
    }
    exit(1);
}

int main(void) {
    printf("Welcome to x86_64-os!\n\n");
    int session = start_session_process();
    for (;;) {
        int status;
        int pid = waitpid(-1, &status, 0);
        if (pid < 0) {
            sleep_ms(100);
            continue;
        }
        if (pid == session) {
            printf("init: shell exited, starting a new one\n");
            sleep_ms(200);
            session = start_session_process();
        }
    }
}
