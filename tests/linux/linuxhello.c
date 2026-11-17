#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <errno.h>

int main(int argc, char **argv) {
    printf("linux hello from a musl binary\n");
    printf("args:");
    for (int i = 0; i < argc; i++)
        printf(" %s", argv[i]);
    printf("\n");
    struct utsname u;
    if (uname(&u) == 0)
        printf("uname: %s %s %s\n", u.sysname, u.release, u.machine);
    char *big = malloc(1 << 20);
    memset(big, 7, 1 << 20);
    long sum = 0;
    for (int i = 0; i < (1 << 20); i += 4096)
        sum += big[i];
    free(big);
    printf("malloc: %ld\n", sum);
    int fd = open("/tmp/linux.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        printf("open failed: %s\n", strerror(errno));
        return 1;
    }
    dprintf(fd, "written by linux code %d\n", 42);
    close(fd);
    FILE *f = fopen("/tmp/linux.txt", "r");
    char line[64] = "";
    if (f) {
        fgets(line, sizeof line, f);
        fclose(f);
    }
    printf("file: %s", line);
    struct stat st;
    if (stat("/tmp/linux.txt", &st) == 0)
        printf("stat: %ld bytes\n", (long)st.st_size);
    char cwd[128];
    if (getcwd(cwd, sizeof cwd))
        printf("cwd: %s\n", cwd);
    printf("pid: %d\n", getpid() > 0);
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    printf("clock: %d\n", ts.tv_sec >= 0);
    printf("missing: %s\n", open("/nope", O_RDONLY) < 0 && errno == ENOENT ? "ENOENT" : "wrong");
    fflush(stdout);
    pid_t child = fork();
    if (child == 0) {
        printf("child says hi\n");
        _exit(7);
    }
    int status = 0;
    waitpid(child, &status, 0);
    printf("child exit: %d\n", WIFEXITED(status) ? WEXITSTATUS(status) : -1);
    printf("env HOME=%s\n", getenv("HOME") ? getenv("HOME") : "(none)");
    return 3;
}
