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
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p && *p != '"')
                p++;
            if (*p)
                *p++ = 0;
            continue;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
    }
    argv[argc] = 0;
    return argc;
}

static void help(void) {
    puts("Available commands:\n");
    puts("  help        Show available commands");
    puts("  clear       Clear terminal");
    puts("  echo        Print text");
    puts("  pwd         Show current directory");
    puts("  ls          List directory");
    puts("  cd          Change directory");
    puts("  mkdir       Create directory");
    puts("  touch       Create file");
    puts("  cat         Read file");
    puts("  write       Write file: write <file> \"text\"");
    puts("  cp          Copy file: cp <from> <to>");
    puts("  rm          Delete file or empty directory");
    puts("  df          Show RAM and disk usage");
    puts("  ps          List processes");
    puts("  kill        Terminate a process: kill <pid>");
    puts("  meminfo     Show memory usage");
    puts("  sysinfo     Show system information");
    puts("  schedinfo   Show scheduler information");
    puts("  uptime      Show running time");
    puts("  reboot      Restart system");
    puts("  shutdown    Power off");
    puts("  sleep       Wait: sleep <seconds>   (add & to run in background)");
    puts("\nFiles under /disk are saved on the virtual disk and survive a reboot.");
    puts("Test programs: hello, crash, stress [n], forktest, fpu [n]");
}

static void show_motd(void) {
    int fd = open("/etc/motd", O_READ);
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
    char cwd[128];

    show_motd();
    for (;;) {
        if (getcwd(cwd, sizeof cwd) < 0)
            strcpy(cwd, "?");
        printf("x86_64-os:%s> ", cwd);
        if (getline(line, sizeof line) < 0)
            continue;
        int argc = split(line, argv);
        if (argc == 0)
            continue;

        if (strcmp(argv[0], "help") == 0) {
            help();
        } else if (strcmp(argv[0], "clear") == 0) {
            write(1, "\f", 1);
        } else if (strcmp(argv[0], "pwd") == 0) {
            puts(cwd);
        } else if (strcmp(argv[0], "cd") == 0) {
            const char *dir = argc > 1 ? argv[1] : "/home/user";
            if (chdir(dir) < 0)
                printf("cd: %s: no such directory\n", dir);
        } else if (strcmp(argv[0], "exit") == 0) {
            puts("the shell keeps running; use shutdown to power off");
        } else {
            int background = 0;
            if (argc > 1 && strcmp(argv[argc - 1], "&") == 0) {
                argv[--argc] = 0;
                background = 1;
            }
            if (argv[0][0] == '/')
                snprintf(path, sizeof path, "%s", argv[0]);
            else
                snprintf(path, sizeof path, "/bin/%s", argv[0]);
            int pid = exec(path, argv);
            if (pid < 0) {
                printf("%s: command not found\n", argv[0]);
                continue;
            }
            if (background) {
                printf("[%d] running in the background\n", pid);
                continue;
            }
            int code = wait(pid);
            if (code != 0)
                printf("[exit %d]\n", code);
        }
    }
}
