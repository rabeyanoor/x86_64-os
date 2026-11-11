#include "../lib/libc.h"

#define MAX_ARGS 16

static int split(char *line, char **argv) {
    int argc = 0;
    char *p = line;
    while (*p && argc < MAX_ARGS - 1) {
        while (*p == ' ' || *p == '\t')
            *p++ = 0;
        if (!*p)
            break;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
    }
    argv[argc] = 0;
    return argc;
}

static void help(void) {
    puts("built-in: help, exit, pid, uptime, mem");
    puts("programs: ls [dir], cat <file>..., echo <text>, hello, crash, stress [n]");
}

static void show_motd(void) {
    int fd = open("/etc/motd");
    if (fd < 0)
        return;
    char buf[256];
    int64_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0)
        write(1, buf, n);
    close(fd);
}

int main(void) {
    char line[256];
    char *argv[MAX_ARGS];
    char path[160];

    show_motd();
    for (;;) {
        printf("$ ");
        if (getline(line, sizeof line) < 0)
            continue;
        int argc = split(line, argv);
        if (argc == 0)
            continue;

        if (strcmp(argv[0], "help") == 0) {
            help();
        } else if (strcmp(argv[0], "exit") == 0) {
            puts("the shell keeps running; there is nothing to exit to");
        } else if (strcmp(argv[0], "pid") == 0) {
            printf("%d\n", getpid());
        } else if (strcmp(argv[0], "mem") == 0) {
            printf("%lu KB free\n", free_kb());
        } else if (strcmp(argv[0], "uptime") == 0) {
            printf("%lu ms\n", uptime_ms());
        } else {
            if (argv[0][0] == '/')
                snprintf(path, sizeof path, "%s", argv[0]);
            else
                snprintf(path, sizeof path, "/bin/%s", argv[0]);
            int pid = exec(path, argv);
            if (pid < 0) {
                printf("%s: command not found\n", argv[0]);
                continue;
            }
            int code = wait(pid);
            if (code != 0)
                printf("[exit %d]\n", code);
        }
    }
}
