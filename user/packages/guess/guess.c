#include <libc.h>

int main(int argc, char **argv) {
    int secret = (int)(uptime_ms() * 7919 % 100) + 1;
    if (argc > 1)
        secret = atoi(argv[1]);
    puts("I picked a number from 1 to 100. Type your guess (q to quit).");
    char line[32];
    for (int tries = 1;; tries++) {
        printf("guess %d> ", tries);
        if (getline(line, sizeof line) < 0 || line[0] == 'q')
            return 0;
        int g = atoi(line);
        if (g == secret) {
            printf("Correct! %d is right, found in %d tries.\n", secret, tries);
            return 0;
        }
        puts(g < secret ? "Higher." : "Lower.");
    }
}
