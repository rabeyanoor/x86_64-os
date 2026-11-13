#include <libc.h>

static const struct { const char *name; int sig; } names[] = {
    { "HUP", SIGHUP }, { "INT", SIGINT }, { "QUIT", SIGQUIT }, { "KILL", SIGKILL },
    { "USR1", SIGUSR1 }, { "USR2", SIGUSR2 }, { "PIPE", SIGPIPE }, { "ALRM", SIGALRM },
    { "TERM", SIGTERM }, { "CHLD", SIGCHLD }, { "CONT", SIGCONT }, { "STOP", SIGSTOP },
    { "TSTP", SIGTSTP }, { "TTIN", SIGTTIN }, { "TTOU", SIGTTOU },
};

static int parse_signal(const char *s) {
    if (*s >= '0' && *s <= '9')
        return atoi(s);
    if (strncmp(s, "SIG", 3) == 0)
        s += 3;
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++)
        if (strcmp(s, names[i].name) == 0)
            return names[i].sig;
    return -1;
}

int main(int argc, char **argv) {
    int sig = SIGTERM, i = 1;
    if (i < argc && argv[i][0] == '-') {
        if (strcmp(argv[i], "-l") == 0) {
            for (unsigned j = 0; j < sizeof names / sizeof names[0]; j++)
                printf("%2d %s\n", names[j].sig, names[j].name);
            return 0;
        }
        sig = parse_signal(argv[i] + 1);
        if (sig < 0 || sig >= NSIG) {
            printf("kill: unknown signal %s\n", argv[i] + 1);
            return 1;
        }
        i++;
    }
    if (i >= argc) {
        puts("usage: kill [-SIGNAL] <pid>   (-<pgid> for a group, kill -l lists signals)");
        return 1;
    }
    int pid = atoi(argv[i]);
    if (pid == getpid()) {
        puts("kill: refusing to kill itself");
        return 1;
    }
    if (kill(pid, sig) < 0) {
        printf("kill: %d: %s\n", pid, strerror(errno));
        return 1;
    }
    if (pid < 0)
        printf("kill: sent signal %d to process group %d\n", sig, -pid);
    else if (sig == SIGTERM || sig == SIGKILL)
        printf("kill: process %d terminated\n", pid);
    else
        printf("kill: sent signal %d to process %d\n", sig, pid);
    return 0;
}
