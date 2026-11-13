#include <libc.h>

#define MAX_ARGS 32
#define MAX_STAGES 4

static const char OP_PIPE[] = "|", OP_IN[] = "<", OP_OUT[] = ">", OP_APPEND[] = ">>";

struct stage {
    char *argv[MAX_ARGS];
    int argc;
};

static int split(char *line, char **argv) {
    int argc = 0;
    char *p = line;
    while (*p && argc < MAX_ARGS - 1) {
        while (*p == ' ' || *p == '\t')
            *p++ = 0;
        if (!*p)
            break;
        if (*p == '|' || *p == '<' || *p == '>') {
            if (*p == '|')
                argv[argc++] = (char *)OP_PIPE;
            else if (*p == '<')
                argv[argc++] = (char *)OP_IN;
            else if (p[1] == '>')
                argv[argc++] = (char *)OP_APPEND, *p++ = 0;
            else
                argv[argc++] = (char *)OP_OUT;
            *p++ = 0;
            continue;
        }
        if (*p == '"') {
            argv[argc++] = ++p;
            while (*p && *p != '"')
                p++;
            if (*p)
                *p++ = 0;
            continue;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '|' && *p != '<' && *p != '>')
            p++;
    }
    argv[argc] = 0;
    return argc;
}

static int is_op(const char *s) {
    return s == OP_PIPE || s == OP_IN || s == OP_OUT || s == OP_APPEND;
}

static int parse(char **argv, int argc, struct stage *st, char **in, char **out, int *append) {
    int n = 0;
    *in = *out = 0;
    *append = 0;
    st[0].argc = 0;
    for (int i = 0; i < argc; i++) {
        if (argv[i] == OP_PIPE) {
            if (st[n].argc == 0 || n + 1 >= MAX_STAGES)
                return -1;
            st[n].argv[st[n].argc] = 0;
            st[++n].argc = 0;
        } else if (argv[i] == OP_IN || argv[i] == OP_OUT || argv[i] == OP_APPEND) {
            if (i + 1 >= argc || is_op(argv[i + 1]))
                return -1;
            if (argv[i] == OP_IN)
                *in = argv[++i];
            else {
                *append = argv[i] == OP_APPEND;
                *out = argv[++i];
            }
        } else {
            st[n].argv[st[n].argc++] = argv[i];
        }
    }
    if (st[n].argc == 0)
        return -1;
    st[n].argv[st[n].argc] = 0;
    return n + 1;
}

static void find_program(const char *name, char *path, int size) {
    struct dirent st;
    if (strchr(name, '/')) {
        snprintf(path, size, "%s", name);
        return;
    }
    snprintf(path, size, "/bin/%s", name);
    if (stat(path, &st) < 0)
        snprintf(path, size, "/usr/local/bin/%s", name);
}

static void help(void);

static int builtin(const char *name) {
    return strcmp(name, "help") == 0 || strcmp(name, "pwd") == 0;
}

static int run_builtin(const char *name) {
    if (strcmp(name, "help") == 0) {
        help();
        return 0;
    }
    char cwd[128];
    if (getcwd(cwd, sizeof cwd) < 0)
        return 1;
    puts(cwd);
    return 0;
}

static void restore(int saved_in, int saved_out) {
    dup2(saved_in, 0);
    dup2(saved_out, 1);
}

static void help(void) {
    puts("Available commands:\n");
    puts("  help        Show available commands");
    puts("  clear       Clear terminal");
    puts("  echo        Print text");
    puts("  pwd         Show current directory");
    puts("  ls          List directory (ls -l for details)");
    puts("  cd          Change directory");
    puts("  mkdir       Create directory");
    puts("  touch       Create file");
    puts("  cat         Read file");
    puts("  write       Write file: write <file> \"text\" (-a appends)");
    puts("  cp          Copy file");
    puts("  rm          Delete file or empty directory");
    puts("  chmod       Change file mode: chmod 644 <file>");
    puts("  stat        Show file metadata");
    puts("  ps          List processes");
    puts("  kill        Terminate a process: kill <pid>");
    puts("  nice        Change priority: nice <pid> <0-7>");
    puts("  top         Resource monitoring");
    puts("  meminfo     Show memory usage");
    puts("  sysinfo     Show system information");
    puts("  schedinfo   Show scheduler information");
    puts("  sched       Change scheduling policy: sched mlfq");
    puts("  uptime      Show running time");
    puts("  mount       List or mount file systems");
    puts("  umount      Unmount a file system");
    puts("  df          Show RAM and disk usage");
    puts("  whoami      Show the current user");
    puts("  pkg         Package manager: pkg list | install | remove | info");
    puts("  sleep       Wait: sleep <seconds> (add & to run in background)");
    puts("  reboot      Restart system");
    puts("  shutdown    Power off");
    puts("  exit        Leave the shell (init starts a new one)");
    puts("  wc grep head  Count, search and cut text");
    puts("\nPipes and redirection: ls | grep txt, echo hi > file, echo more >> file, wc < file");
    puts("\nTests and tools: memtest, schedtest, schedsim, sectest, bench, forktest,");
    puts("threads, deadlock, fpu, hello, crash, stress");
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

static void run_line(char **argv, int argc, int background) {
    struct stage st[MAX_STAGES];
    char *in, *out;
    int append;
    int n = parse(argv, argc, st, &in, &out, &append);
    if (n < 0) {
        puts("sh: syntax error");
        return;
    }
    int saved_in = dup(0), saved_out = dup(1);
    if (saved_in < 0 || saved_out < 0) {
        printf("sh: %s\n", strerror(errno));
        close(saved_in);
        close(saved_out);
        return;
    }
    int pids[MAX_STAGES];
    int started = 0, next_in = -1;
    char path[160];
    for (int i = 0; i < n; i++) {
        const char *err = 0, *what = 0;
        int fd = -1;
        if (i > 0) {
            dup2(next_in, 0);
            close(next_in);
            next_in = -1;
        } else if (in) {
            fd = open(in, O_READ);
            if (fd < 0)
                err = strerror(errno), what = in;
            else
                dup2(fd, 0), close(fd);
        }
        if (!err && i < n - 1) {
            int p[2];
            if (pipe(p) < 0) {
                err = strerror(errno), what = "pipe";
            } else {
                dup2(p[1], 1);
                close(p[1]);
                next_in = p[0];
            }
        } else if (!err && out) {
            fd = open(out, O_WRITE | O_CREATE | (append ? O_APPEND : O_TRUNC));
            if (fd < 0)
                err = strerror(errno), what = out;
            else
                dup2(fd, 1), close(fd);
        } else if (!err) {
            dup2(saved_out, 1);
        }
        int pid = -1;
        if (!err && builtin(st[i].argv[0])) {
            pid = fork();
            if (pid == 0)
                exit(run_builtin(st[i].argv[0]));
            if (pid < 0)
                err = strerror(errno), what = st[i].argv[0];
        } else if (!err) {
            find_program(st[i].argv[0], path, sizeof path);
            pid = exec(path, st[i].argv);
            if (pid < 0) {
                what = st[i].argv[0];
                err = errno == ENOENT ? "command not found" : strerror(errno);
            }
        }
        if (err) {
            restore(saved_in, saved_out);
            printf("%s: %s\n", what, err);
            break;
        }
        pids[started++] = pid;
    }
    if (next_in >= 0)
        close(next_in);
    restore(saved_in, saved_out);
    close(saved_in);
    close(saved_out);
    if (started == 0)
        return;
    if (background) {
        for (int i = 0; i < started; i++)
            printf("[%d] running in the background\n", pids[i]);
        return;
    }
    int code = 0, last = pids[started - 1];
    for (int i = 0; i < started; i++)
        setfg(pids[i]);
    waitpid(last, &code, 0);
    setfg(0);
    for (int i = 0; i < started - 1; i++) {
        int c;
        if (code == -SIGINT || code == -SIGKILL)
            kill(pids[i], SIGKILL);
        waitpid(pids[i], &c, 0);
    }
    if (code == -SIGINT || code == -SIGKILL)
        puts("[interrupted]");
    else if (code != 0)
        printf("[exit %d]\n", code);
}

int main(void) {
    char line[256];
    char *argv[MAX_ARGS];
    setfg(0);
    show_motd();
    for (;;) {
        int done, status;
        while ((done = waitpid(-1, &status, WNOHANG)) > 0)
            printf("[%d] done, exit %d\n", done, status);
        printf("minios> ");
        if (getline(line, sizeof line) < 0)
            continue;
        int argc = split(line, argv);
        if (argc == 0)
            continue;

        if (strcmp(argv[0], "clear") == 0) {
            write(1, "\f", 1);
        } else if (strcmp(argv[0], "cd") == 0) {
            const char *dir = argc > 1 ? argv[1] : "/home/user";
            if (chdir(dir) < 0)
                printf("cd: %s: %s\n", dir, errno == ENOENT ? "no such directory" : strerror(errno));
        } else if (strcmp(argv[0], "exit") == 0) {
            return 0;
        } else {
            int background = 0;
            if (argc > 1 && strcmp(argv[argc - 1], "&") == 0) {
                argv[--argc] = 0;
                background = 1;
            }
            run_line(argv, argc, background);
        }
    }
}
