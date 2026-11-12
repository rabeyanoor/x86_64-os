#include <libc.h>

int main(int argc, char **argv) {
    printf("Hello from user mode! pid %d, %d argument(s)\n", getpid(), argc);
    for (int i = 0; i < argc; i++)
        printf("  argv[%d] = %s\n", i, argv[i]);
    char *a = malloc(100), *b = malloc(5000);
    if (!a || !b) {
        puts("hello: out of memory");
        return 1;
    }
    strcpy(a, "malloc works");
    memset(b, 'x', 4999);
    b[4999] = 0;
    printf("%s, %lu bytes in the big block\n", a, strlen(b));
    free(a);
    free(b);
    return 0;
}
