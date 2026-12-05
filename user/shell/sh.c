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
    puts("  cores       Show CPU cores; cores bench runs work on all of them");
    puts("  wget        Download into a file: wget https://example.com/file.txt");
    puts("  curl        Print a web address: curl https://example.com/");
    puts("  play        Play sound: play <file.wav>, play --tone 440 500");
    puts("  schedinfo   Show scheduler information");
    puts("  sched       Change scheduling policy: sched mlfq");
    puts("  uptime      Show running time");
    puts("  mount       List or mount file systems");
    puts("  umount      Unmount a file system");
    puts("  df          Show RAM and disk usage");
    puts("  whoami id   Show the current user");
    puts("  su          Become another user: su (root), su <user>");
    puts("  passwd      Change a password: passwd, passwd <user>");
    puts("  useradd     Add a user (as root): useradd [-a] <name>");
    puts("  login       Log in as another user (as root)");
    puts("  xpm         Package manager: search | install | remove | update | upgrade | verify");
    puts("  pkg         Short form of xpm (list | install | remove | info)");
    puts("  sleep       Wait: sleep <seconds> (add & to run in background)");
    puts("  reboot      Restart system");
    puts("  shutdown    Power off");
    puts("  jobs        List background and stopped jobs");
    puts("  fg / bg     Continue a job in the foreground / background: fg %1");
    puts("  exit        Leave the shell (init starts a new one)");
    puts("  wc grep head  Count, search and cut text");
    puts("\nCtrl+C interrupts and Ctrl+Z stops the foreground job.");
    puts("Up/Down recall commands, Tab completes names, PgUp/PgDn scroll back.");
    puts("\nPipes and redirection: ls | grep txt, echo hi > file, echo more >> file, wc < file");
    puts("\nStatic Linux x86_64 programs run directly: /disk/busybox ls -l");
    puts("\nTests and tools: memtest, schedtest, schedsim, sectest, bench, forktest,");
    puts("threads, deadlock, fpu, hello, crash, stress");
}

static char host[32];

static void load_host(void) {
    strcpy(host, "x86_64-os");
    int fd = open("/etc/config", O_READ);
    if (fd < 0)
        return;
    struct reader r;
    reader_init(&r, fd);
    char line[128];
    while (read_line(&r, line, sizeof line) > 0)
        if (strncmp(line, "hostname=", 9) == 0 && line[9])
            snprintf(host, sizeof host, "%s", line + 9);
    close(fd);
}

static void prompt(void) {
    static int cached_uid = -1;
    static struct passwd pw;
    int uid = geteuid();
    if (uid != cached_uid) {
        if (getpwuid(uid, &pw) < 0) {
            snprintf(pw.name, sizeof pw.name, "%d", uid);
            pw.home[0] = 0;
        }
        cached_uid = uid;
    }
    char cwd[128];
    if (getcwd(cwd, sizeof cwd) < 0)
        strcpy(cwd, "?");
    int n = strlen(pw.home);
    const char *shown = cwd;
    char rel[130];
    if (n > 1 && strncmp(cwd, pw.home, n) == 0 && (cwd[n] == 0 || cwd[n] == '/')) {
        snprintf(rel, sizeof rel, "~%s", cwd + n);
        shown = rel;
    }
    printf("\x1b[1;%dm%s@%s\x1b[0m:\x1b[1;34m%s\x1b[0m%c ", uid == 0 ? 31 : 32, pw.name, host, shown,
           uid == 0 ? '#' : '$');
}

static const char *home_dir(void) {
    static struct passwd pw;
    return getpwuid(geteuid(), &pw) == 0 && pw.home[0] ? pw.home : "/";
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

#define MAX_JOBS 8
#define MAX_FDS 16

struct job {
    int id;
    int pgid;
    int n;
    int pids[MAX_STAGES];
    int done[MAX_STAGES];
    int status[MAX_STAGES];
    int stopped;
    int told;
    char cmd[64];
};

static struct job jobs[MAX_JOBS];
static int shell_pgid, interactive;
static const int job_signals[] = { SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU };

static void job_signals_to(sighandler_t h) {
    for (unsigned i = 0; i < sizeof job_signals / sizeof job_signals[0]; i++)
        signal(job_signals[i], h);
}

static void init_job_control(void) {
    job_signals_to(SIG_IGN);
    setsid();
    shell_pgid = getpgrp();
    interactive = tcsetpgrp(0, shell_pgid) == 0;
}

static void append_text(char *dst, const char *src, int size) {
    int n = strlen(dst);
    while (*src && n < size - 1)
        dst[n++] = *src++;
    dst[n] = 0;
}

static struct job *new_job(char **argv, int argc) {
    int id = 1;
    for (int i = 0; i < MAX_JOBS; i++)
        if (jobs[i].id >= id)
            id = jobs[i].id + 1;
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &jobs[i];
        if (j->id)
            continue;
        memset(j, 0, sizeof *j);
        j->id = id;
        for (int k = 0; k < argc; k++) {
            if (k)
                append_text(j->cmd, " ", sizeof j->cmd);
            append_text(j->cmd, argv[k], sizeof j->cmd);
        }
        return j;
    }
    return 0;
}

static int job_finished(struct job *j) {
    for (int i = 0; i < j->n; i++)
        if (!j->done[i])
            return 0;
    return 1;
}

static void mark(int pid, int status) {
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &jobs[i];
        for (int k = 0; j->id && k < j->n; k++) {
            if (j->pids[k] != pid)
                continue;
            if (WIFSTOPPED(status)) {
                if (!j->stopped)
                    j->told = 0;
                j->stopped = 1;
            } else if (WIFCONTINUED(status)) {
                j->stopped = 0;
            } else {
                j->done[k] = 1;
                j->status[k] = status;
            }
            return;
        }
    }
}

static struct job *find_job(int argc, char **argv) {
    struct job *best = 0;
    int want = argc > 1 ? atoi(argv[1][0] == '%' ? argv[1] + 1 : argv[1]) : 0;
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &jobs[i];
        if (!j->id || job_finished(j))
            continue;
        if (want ? j->id == want : !best || j->id > best->id)
            best = j;
    }
    return best;
}

static void wait_job(struct job *j) {
    while (!job_finished(j) && !j->stopped) {
        int status;
        int pid = waitpid(-j->pgid, &status, WUNTRACED);
        if (pid < 0)
            break;
        mark(pid, status);
    }
}

static void foreground(struct job *j, int cont) {
    if (interactive)
        tcsetpgrp(0, j->pgid);
    if (cont) {
        j->stopped = 0;
        kill(-j->pgid, SIGCONT);
    }
    wait_job(j);
    if (interactive)
        tcsetpgrp(0, shell_pgid);
    if (j->stopped) {
        j->told = 1;
        printf("\n[%d] stopped  %s\n", j->id, j->cmd);
        return;
    }
    int code = j->status[j->n - 1];
    if (code == -SIGINT || code == -SIGKILL)
        puts("[interrupted]");
    else if (code == -SIGHUP || code == -SIGTERM || code == -SIGQUIT)
        printf("[terminated by signal %d]\n", -code);
    else if (code != 0)
        printf("[exit %d]\n", code);
    j->id = 0;
}

static void report_jobs(void) {
    int pid, status;
    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED)) > 0)
        mark(pid, status);
    for (int i = 0; i < MAX_JOBS; i++) {
        struct job *j = &jobs[i];
        if (!j->id)
            continue;
        if (job_finished(j)) {
            int code = j->status[j->n - 1];
            if (code)
                printf("[%d] done, exit %d  %s\n", j->id, code, j->cmd);
            else
                printf("[%d] done  %s\n", j->id, j->cmd);
            j->id = 0;
        } else if (j->stopped && !j->told) {
            j->told = 1;
            printf("[%d] stopped  %s\n", j->id, j->cmd);
        }
    }
}

static void list_jobs(void) {
    for (int i = 0; i < MAX_JOBS; i++)
        if (jobs[i].id && !job_finished(&jobs[i]))
            printf("[%d] %-8s %d  %s\n", jobs[i].id, jobs[i].stopped ? "stopped" : "running",
                   jobs[i].pgid, jobs[i].cmd);
}

static int launch(struct stage *st, const char *path, int pgid, int fg) {
    int pid = fork();
    if (pid != 0) {
        if (pid > 0)
            setpgid(pid, pgid ? pgid : pid);
        return pid;
    }
    setpgid(0, pgid);
    if (fg && interactive)
        tcsetpgrp(0, getpgrp());
    job_signals_to(SIG_DFL);
    for (int fd = 3; fd < MAX_FDS; fd++)
        close(fd);
    if (builtin(st->argv[0]))
        exit(run_builtin(st->argv[0]));
    execve(path, st->argv);
    printf("%s: %s\n", st->argv[0], strerror(errno));
    exit(127);
}

static void run_line(char **argv, int argc, int background) {
    struct stage st[MAX_STAGES];
    char *in, *out;
    int append;
    struct job *j = new_job(argv, argc);
    if (!j) {
        puts("sh: too many jobs");
        return;
    }
    int n = parse(argv, argc, st, &in, &out, &append);
    if (n < 0) {
        puts("sh: syntax error");
        j->id = 0;
        return;
    }
    int saved_in = dup(0), saved_out = dup(1);
    if (saved_in < 0 || saved_out < 0) {
        printf("sh: %s\n", strerror(errno));
        close(saved_in);
        close(saved_out);
        j->id = 0;
        return;
    }
    int next_in = -1;
    char path[160];
    for (int i = 0; i < n; i++) {
        const char *err = 0, *what = 0;
        int fd = -1;
        struct dirent info;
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
        if (!err && !builtin(st[i].argv[0])) {
            find_program(st[i].argv[0], path, sizeof path);
            if (stat(path, &info) < 0)
                err = "command not found", what = st[i].argv[0];
        }
        int pid = -1;
        if (!err) {
            pid = launch(&st[i], path, j->pgid, !background);
            if (pid < 0)
                err = strerror(errno), what = st[i].argv[0];
        }
        if (err) {
            restore(saved_in, saved_out);
            printf("%s: %s\n", what, err);
            break;
        }
        if (!j->pgid)
            j->pgid = pid;
        j->pids[j->n++] = pid;
    }
    if (next_in >= 0)
        close(next_in);
    restore(saved_in, saved_out);
    close(saved_in);
    close(saved_out);
    if (j->n == 0) {
        j->id = 0;
        return;
    }
    if (background) {
        printf("[%d] running in the background, job %%%d\n", j->pgid, j->id);
        return;
    }
    foreground(j, 0);
}

static void resume(int argc, char **argv, int fg) {
    struct job *j = find_job(argc, argv);
    if (!j) {
        printf("%s: no such job\n", argv[0]);
        return;
    }
    if (fg) {
        puts(j->cmd);
        foreground(j, 1);
    } else {
        printf("[%d] %s &\n", j->id, j->cmd);
        j->stopped = 0;
        j->told = 1;
        kill(-j->pgid, SIGCONT);
    }
}

int main(void) {
    char line[256];
    char *argv[MAX_ARGS];
    init_job_control();
    load_host();
    show_motd();
    for (;;) {
        report_jobs();
        prompt();
        if (getline(line, sizeof line) < 0)
            continue;
        int argc = split(line, argv);
        if (argc == 0)
            continue;

        if (strcmp(argv[0], "clear") == 0) {
            write(1, "\f", 1);
        } else if (strcmp(argv[0], "cd") == 0) {
            const char *dir = argc > 1 ? argv[1] : home_dir();
            if (chdir(dir) < 0)
                printf("cd: %s: %s\n", dir, errno == ENOENT ? "no such directory" : strerror(errno));
        } else if (strcmp(argv[0], "exit") == 0) {
            return 0;
        } else if (strcmp(argv[0], "jobs") == 0) {
            report_jobs();
            list_jobs();
        } else if (strcmp(argv[0], "fg") == 0 || strcmp(argv[0], "bg") == 0) {
            resume(argc, argv, argv[0][0] == 'f');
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
