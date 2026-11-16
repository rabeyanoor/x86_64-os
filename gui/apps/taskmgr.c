#include <gui/apps.h>
#include <gui/window_manager.h>
#include <gui/widgets.h>
#include <gui/ui.h>
#include <gui/notification.h>
#include <process/process.h>
#include <process/scheduler.h>
#include <drivers/timer.h>
#include <mm/heap.h>
#include <lib/printf.h>
#include <lib/string.h>

#define ROWS   32
#define ROW_H  18
#define TOP    26

struct taskmgr {
    int selected;
    struct proc_info now[ROWS], before[ROWS];
    int n, nb;
    uint64_t pct[ROWS];
    uint64_t sampled, total0;
};

static const char *names[] = { "NEW", "READY", "RUNNING", "BLOCKED", "BLOCKED", "TERMINATED" };

static void sample(struct taskmgr *t) {
    uint64_t now = uptime_ms();
    if (t->sampled && now - t->sampled < 1000)
        return;
    memcpy(t->before, t->now, sizeof t->now);
    t->nb = t->n;
    t->n = process_list(t->now, ROWS);
    uint64_t span = t->sampled ? now - t->sampled : 0;
    for (int i = 0; i < t->n; i++) {
        uint64_t prev = t->now[i].cpu_ms;
        for (int j = 0; j < t->nb; j++)
            if (t->before[j].pid == t->now[i].pid)
                prev = t->before[j].cpu_ms;
        t->pct[i] = span ? (t->now[i].cpu_ms - prev) * 100 / span : 0;
    }
    t->sampled = now;
}

static void taskmgr_draw(struct window *w, struct surface *s, int x, int y) {
    struct taskmgr *t = w->data;
    sample(t);
    ui_background(s, x, y, w->w, w->h);
    gfx_fill(s, x, y, w->w, TOP - 4, UI_SIDE);
    gfx_fill(s, x, y + TOP - 5, w->w, 1, UI_LINE);
    gfx_mono(s, x + 8, y + 3, "PID  PROCESS      STATE       CPU   MEM", UI_DIM);
    for (int i = 0; i < t->n; i++) {
        struct proc_info *p = &t->now[t->n - 1 - i];
        int ry = y + TOP + i * ROW_H;
        if (p->pid == t->selected)
            gfx_round(s, x + 4, ry - 1, w->w - 8, ROW_H, 5, ui_accent(), 170);
        char line[80];
        ksnprintf(line, sizeof line, "%-4d %-12s %-10s %3lu%% %4lu KB", p->pid, p->name,
                  p->state >= 0 && p->state <= 5 ? names[p->state] : "?", t->pct[t->n - 1 - i], p->mem_kb);
        gfx_mono(s, x + 8, ry, line, p->pid == t->selected ? 0xFFFFFF : UI_TEXT);
    }
    struct sched_stats st;
    sched_get_stats(&st);
    char line[96];
    ksnprintf(line, sizeof line, "%d processes  Scheduler: %s  Quantum: %lu ms", process_count(),
              sched_policy_name(st.policy), st.quantum_ms);
    gfx_fill(s, x, y + w->h - 58, w->w, 1, UI_LINE);
    ui_text_fit(s, x + 8, y + w->h - 26, w->w - 16, line, UI_DIM);
    gfx_round(s, x + w->w - 100, y + w->h - 50, 92, 22, 6, UI_BAD, 255);
    gfx_text(s, x + w->w - 100 + (92 - gfx_text_width("End task")) / 2, y + w->h - 47, "End task", 0xFFFFFF);
}

static void taskmgr_click(struct window *w, int x, int y) {
    struct taskmgr *t = w->data;
    if (widget_inside(x, y, w->w - 100, w->h - 50, 92, 22)) {
        if (t->selected <= 0)
            notify("Select a process first");
        else if (process_kill(t->selected, UID_ROOT) == 0)
            notify("Ended process %d", t->selected);
        else
            notify("Cannot end process %d", t->selected);
        t->selected = 0;
        return;
    }
    int row = (y - TOP) / ROW_H;
    if (y >= TOP && row < t->n)
        t->selected = t->now[t->n - 1 - row].pid;
}

struct window *taskmgr_create(int x, int y) {
    struct taskmgr *t = kzalloc(sizeof *t);
    struct window *w = wm_create("Task Manager", x, y, 470, 300);
    w->data = t;
    w->draw = taskmgr_draw;
    w->click = taskmgr_click;
    return w;
}
