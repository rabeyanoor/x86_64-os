#include <libc.h>

static void result(const char *name, uint64_t value, const char *unit) {
    printf("BENCH %-26s %8lu %s\n", name, value, unit);
}

static uint64_t now_us(void) {
    return uptime_ms() * 1000;
}

static uint64_t file_rate(const char *path, int write_mode, int kb) {
    static char buf[4096];
    memset(buf, 'x', sizeof buf);
    uint64_t start = uptime_ms();
    int fd = open(path, write_mode ? O_CREATE | O_TRUNC : O_READ);
    if (fd < 0)
        return 0;
    for (int i = 0; i < kb / 4; i++)
        if ((write_mode ? write(fd, buf, sizeof buf) : read(fd, buf, sizeof buf)) <= 0)
            break;
    close(fd);
    uint64_t ms = uptime_ms() - start;
    return ms ? (uint64_t)kb * 1000 / ms : (uint64_t)kb * 1000;
}

int main(void) {
    struct sys_info si;
    sysinfo(&si);
    result("boot_to_init", si.boot_ms, "ms");

    uint64_t start = now_us();
    for (int i = 0; i < 20000; i++)
        getpid();
    result("syscall_latency", (now_us() - start) * 1000 / 20000, "ns");

    struct sched_info s0, s1;
    schedinfo(&s0);
    start = uptime_ms();
    int pid = fork();
    for (int i = 0; i < 2000; i++)
        yield();
    if (pid == 0)
        exit(0);
    wait(pid);
    uint64_t ms = uptime_ms() - start;
    schedinfo(&s1);
    uint64_t sw = s1.switches - s0.switches;
    result("context_switch", sw ? ms * 1000000 / sw : 0, "ns");

    start = now_us();
    for (int i = 0; i < 5000; i++) {
        void *p = malloc(64 + i % 512);
        free(p);
    }
    result("malloc_free", (now_us() - start) * 1000 / 5000, "ns");

    char *area = sbrk(4 * 1024 * 1024);
    start = now_us();
    for (int i = 0; i < 1024; i++)
        area[i * 4096] = 1;
    result("page_fault", (now_us() - start) * 1000 / 1024, "ns");

    start = uptime_ms();
    for (int i = 0; i < 30; i++) {
        int c = fork();
        if (c == 0)
            exit(0);
        wait(c);
    }
    result("fork_exit_wait", (uptime_ms() - start) * 1000 / 30, "us");

    result("ramfs_write", file_rate("/tmp/bench.dat", 1, 1024), "KB/s");
    result("ramfs_read", file_rate("/tmp/bench.dat", 0, 1024), "KB/s");
    unlink("/tmp/bench.dat");
    if (si.disk_total_kb) {
        result("disk_write", file_rate("/disk/bench.dat", 1, 256), "KB/s");
        result("disk_read", file_rate("/disk/bench.dat", 0, 256), "KB/s");
        unlink("/disk/bench.dat");
    }

    schedset(SCHED_RR, 10);
    schedinfo(&s0);
    int kids[4];
    for (int i = 0; i < 4; i++) {
        kids[i] = fork();
        if (kids[i] == 0) {
            volatile uint64_t x = 0;
            for (uint64_t j = 0; j < 4000000; j++)
                x += j;
            exit((int)(x & 0));
        }
    }
    for (int i = 0; i < 4; i++)
        wait(kids[i]);
    schedinfo(&s1);
    result("rr_avg_waiting", s1.avg_wait_ms, "ms");
    result("rr_avg_turnaround", s1.avg_turnaround_ms, "ms");
    result("rr_avg_response", s1.avg_response_ms, "ms");

    schedinfo(&s0);
    sleep_ms(1000);
    schedinfo(&s1);
    uint64_t ticks = s1.total_ticks - s0.total_ticks, idle = s1.idle_ticks - s0.idle_ticks;
    result("idle_cpu_usage", ticks ? (ticks - idle) * 100 / ticks : 0, "%");
    return 0;
}
