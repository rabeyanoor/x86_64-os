#include <libc.h>

static volatile uint64_t sink;

static void work(uint64_t rounds) {
    uint64_t x = 1;
    for (uint64_t i = 0; i < rounds; i++)
        x = x * 6364136223846793005ULL + 1442695040888963407ULL;
    sink = x;
}

static uint64_t run(int jobs, uint64_t rounds) {
    uint64_t start = uptime_ms();
    int pids[16];
    for (int i = 0; i < jobs; i++) {
        pids[i] = fork();
        if (pids[i] == 0) {
            work(rounds);
            exit(0);
        }
    }
    for (int i = 0; i < jobs; i++)
        if (pids[i] > 0)
            waitpid(pids[i], 0, 0);
    return uptime_ms() - start;
}

static void show(void) {
    struct sys_info s;
    if (sysinfo(&s) < 0) {
        perror("sysinfo");
        return;
    }
    printf("CPU cores online: %lu\n", s.cpus);
    for (uint64_t i = 0; i < s.cpus && i < 16; i++) {
        uint64_t total = s.cpu_busy_ms[i] + s.cpu_idle_ms[i];
        printf("  core %lu: busy %lu ms, idle %lu ms, %lu%% used\n", i, s.cpu_busy_ms[i], s.cpu_idle_ms[i],
               total ? s.cpu_busy_ms[i] * 100 / total : 0);
    }
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "bench") == 0) {
        int jobs = argc >= 3 ? atoi(argv[2]) : 4;
        uint64_t rounds = argc >= 4 ? (uint64_t)atoi(argv[3]) * 1000000ULL : 200000000ULL;
        if (jobs < 1 || jobs > 16) {
            printf("cores: jobs must be 1 to 16\n");
            return 1;
        }
        uint64_t one = run(1, rounds);
        uint64_t many = run(jobs, rounds);
        printf("cores bench: 1 job %lu ms, %d jobs %lu ms\n", one, jobs, many);
        if (many)
            printf("cores bench: speedup %lu.%02lux\n", one * jobs / many, one * jobs * 100 / many % 100);
        show();
        return 0;
    }
    show();
    return 0;
}
