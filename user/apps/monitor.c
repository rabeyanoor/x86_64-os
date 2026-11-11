#include <gui.h>

#define SAMPLES 60

static uint8_t cpu[SAMPLES], ram[SAMPLES];
static int count;

static void push(uint8_t *list, uint8_t v) {
    if (count < SAMPLES) {
        list[count] = v;
        return;
    }
    memmove(list, list + 1, SAMPLES - 1);
    list[SAMPLES - 1] = v;
}

static void draw(struct canvas *c, struct sched_info *s, struct mem_info *m, struct net_info *n, int procs) {
    char line[96];
    int gw = c->w - 24;
    int n_samples = count < SAMPLES ? count : SAMPLES;
    gui_fill(c, 0, 0, c->w, c->h, RGB(240, 243, 248));
    snprintf(line, sizeof line, "CPU usage: %d%%   (%s, %lu ms quantum)", n_samples ? cpu[n_samples - 1] : 0,
             s->policy_name, s->quantum_ms);
    gui_text(c, 12, 8, line, RGB(30, 40, 60));
    gui_graph(c, 12, 28, gw, 90, cpu, n_samples, RGB(80, 200, 120));
    snprintf(line, sizeof line, "Memory: %lu MB used of %lu MB (kernel %lu MB, user %lu KB)",
             m->used_kb / 1024, m->total_kb / 1024, m->kernel_kb / 1024, m->user_kb);
    gui_text(c, 12, 128, line, RGB(30, 40, 60));
    gui_graph(c, 12, 148, gw, 90, ram, n_samples, RGB(90, 150, 240));
    snprintf(line, sizeof line, "Processes: %d   Threads: %lu   Context switches: %lu", procs, s->threads, s->switches);
    gui_text(c, 12, 250, line, RGB(30, 40, 60));
    snprintf(line, sizeof line, "Network: %lu packets in, %lu packets out", n->rx_packets, n->tx_packets);
    gui_text(c, 12, 270, line, RGB(30, 40, 60));
}

int main(void) {
    struct canvas c;
    int win = gui_window("System Monitor", 520, 300, &c);
    if (win < 0) {
        printf("monitor: %s (start it from the desktop)\n", strerror(errno));
        return 1;
    }
    struct sched_info prev, s;
    schedinfo(&prev);
    for (;;) {
        struct gui_event ev;
        int got = gui_event(win, &ev, 1000);
        if (got > 0 && ev.type == GUI_CLOSE)
            return 0;
        if (got > 0 && ev.type == GUI_RESIZE)
            gui_resize(&c, ev.w, ev.h);
        if (got > 0 && ev.type != GUI_RESIZE)
            continue;
        struct mem_info m;
        struct net_info n;
        struct proc_info list[64];
        schedinfo(&s);
        meminfo(&m);
        netinfo(&n);
        int procs = ps(list, 64);
        uint64_t ticks = s.total_ticks - prev.total_ticks, idle = s.idle_ticks - prev.idle_ticks;
        prev = s;
        push(cpu, (uint8_t)(ticks ? (ticks - idle) * 100 / ticks : 0));
        push(ram, (uint8_t)(m.total_kb ? m.used_kb * 100 / m.total_kb : 0));
        if (count < SAMPLES)
            count++;
        draw(&c, &s, &m, &n, procs);
        gui_present(win, &c);
    }
}
