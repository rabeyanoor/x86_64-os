#include <libc.h>

int main(void) {
    int counter = 100;
    char *note = malloc(32);
    if (!note) {
        puts("forktest: out of memory");
        return 1;
    }
    strcpy(note, "parent data");
    int parent = getpid();

    int pid = fork();
    if (pid < 0) {
        printf("forktest: fork failed\n");
        return 1;
    }
    if (pid == 0) {
        counter += 1;
        strcpy(note, "changed by child");
        printf("child:  pid %d, counter %d, note \"%s\"\n", getpid(), counter, note);
        exit(7);
    }
    int code = wait(pid);
    printf("parent: pid %d, child %d exited with %d\n", parent, pid, code);
    printf("parent: counter %d, note \"%s\"\n", counter, note);

    int kids[3];
    for (int i = 0; i < 3; i++) {
        kids[i] = fork();
        if (kids[i] == 0) {
            sleep_ms(30 * (3 - i));
            exit(10 + i);
        }
    }
    int sum = 0;
    for (int i = 0; i < 3; i++)
        sum += wait(kids[i]);
    int ok = code == 7 && counter == 100 && strcmp(note, "parent data") == 0 && sum == 33;
    printf("forktest: %s\n", ok ? "ok" : "FAILED");
    return ok ? 0 : 1;
}
