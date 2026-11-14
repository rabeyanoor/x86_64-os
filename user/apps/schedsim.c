#include <libc.h>

#define MAXP 8
#define MAXT 512

struct job {
    int burst, arrival, priority;
    int remaining, start, finish, level, used, queued;
};

static struct job jobs[MAXP];
static int njobs, quantum = 2;
static char gantt[MAXT];
static int switches;

static int queue[MAXP * 4], qlen;

static void push(int i) { queue[qlen++] = i; jobs[i].queued = 1; }

static int take(int pos) {
    int i = queue[pos];
    for (int k = pos; k < qlen - 1; k++)
        queue[k] = queue[k + 1];
    qlen--;
    jobs[i].queued = 0;
    return i;
}

static int best(int policy) {
    if (!qlen)
        return -1;
    int b = 0;
    for (int k = 1; k < qlen; k++) {
        struct job *x = &jobs[queue[k]], *y = &jobs[queue[b]];
        if ((policy == SCHED_SJF && x->burst < y->burst) ||
            (policy == SCHED_PRIORITY && x->priority < y->priority) ||
            (policy == SCHED_MLFQ && x->level < y->level))
            b = k;
    }
    return b;
}

static int simulate(int policy) {
    for (int i = 0; i < njobs; i++) {
        jobs[i].remaining = jobs[i].burst;
        jobs[i].start = -1;
        jobs[i].level = jobs[i].used = jobs[i].queued = 0;
    }
    qlen = 0;
    switches = 0;
    int cur = -1, last = -1, done = 0, t = 0;
    while (done < njobs && t < MAXT) {
        for (int i = 0; i < njobs; i++)
            if (jobs[i].arrival == t)
                push(i);
        if (cur >= 0) {
            struct job *c = &jobs[cur];
            int slice = policy == SCHED_MLFQ ? quantum << c->level : quantum;
            int expired = (policy == SCHED_RR || policy == SCHED_MLFQ) && c->used >= slice;
            int b = best(policy);
            int preempt = b >= 0 && ((policy == SCHED_PRIORITY && jobs[queue[b]].priority < c->priority) ||
                                     (policy == SCHED_MLFQ && jobs[queue[b]].level < c->level));
            if (expired || preempt) {
                if (expired && policy == SCHED_MLFQ && c->level < 2)
                    c->level++;
                c->used = 0;
                push(cur);
                cur = -1;
            }
        }
        if (cur < 0) {
            int b = policy == SCHED_FCFS || policy == SCHED_RR ? (qlen ? 0 : -1) : best(policy);
            if (b >= 0)
                cur = take(b);
        }
        if (cur < 0) {
            gantt[t++] = '-';
            continue;
        }
        if (last >= 0 && last != cur)
            switches++;
        last = cur;
        struct job *c = &jobs[cur];
        if (c->start < 0)
            c->start = t;
        gantt[t++] = '1' + cur;
        c->remaining--;
        c->used++;
        if (c->remaining == 0) {
            c->finish = t;
            c->used = 0;
            cur = -1;
            done++;
        }
    }
    return t;
}

static const char *names[] = { "FCFS", "SJF", "Priority", "Round Robin", "MLFQ" };

static void print_fixed(const char *label, int hundredths) {
    printf("%-26s %d.%02d ms\n", label, hundredths / 100, hundredths % 100);
}

static void report(int policy, int *avg) {
    int end = simulate(policy);
    printf("\n== %s ==\nGantt: |", names[policy]);
    for (int t = 0; t < end;) {
        int s = t;
        while (t < end && gantt[t] == gantt[s])
            t++;
        if (gantt[s] == '-')
            printf(" idle %d-%d |", s, t);
        else
            printf(" P%c %d-%d |", gantt[s], s, t);
    }
    int wait = 0, tat = 0, resp = 0, busy = 0;
    for (int i = 0; i < njobs; i++) {
        struct job *j = &jobs[i];
        tat += j->finish - j->arrival;
        wait += j->finish - j->arrival - j->burst;
        resp += j->start - j->arrival;
        busy += j->burst;
    }
    printf("\n");
    print_fixed("Average Waiting Time:", wait * 100 / njobs);
    print_fixed("Average Turnaround Time:", tat * 100 / njobs);
    print_fixed("Average Response Time:", resp * 100 / njobs);
    printf("%-26s %d\n", "Context Switches:", switches);
    printf("%-26s %d%%\n", "CPU Utilization:", end ? busy * 100 / end : 0);
    avg[0] = wait * 100 / njobs;
    avg[1] = tat * 100 / njobs;
    avg[2] = resp * 100 / njobs;
    avg[3] = switches;
}

int main(int argc, char **argv) {
    int first = 1;
    if (argc > 2 && strcmp(argv[1], "-q") == 0) {
        quantum = atoi(argv[2]);
        first = 3;
    }
    if (argc > first) {
        for (int i = first; i < argc && njobs < MAXP; i++) {
            char *p = argv[i];
            jobs[njobs].burst = (int)strtol(p, &p, 10);
            if (*p == ':')
                jobs[njobs].arrival = (int)strtol(p + 1, &p, 10);
            if (*p == ':')
                jobs[njobs].priority = (int)strtol(p + 1, &p, 10);
            njobs++;
        }
    } else {
        int burst[3] = { 10, 5, 8 }, prio[3] = { 2, 3, 1 };
        for (int i = 0; i < 3; i++) {
            jobs[i].burst = burst[i];
            jobs[i].priority = prio[i];
        }
        njobs = 3;
    }
    if (quantum < 1)
        quantum = 1;
    printf("x86_64-os scheduling simulator (time quantum %d ms)\n\n", quantum);
    printf("Process  Burst  Arrival  Priority\n");
    for (int i = 0; i < njobs; i++)
        printf("P%-7d %-6d %-8d %d\n", i + 1, jobs[i].burst, jobs[i].arrival, jobs[i].priority);
    int results[5][4];
    for (int p = 0; p < 5; p++)
        report(p, results[p]);
    printf("\n%-12s %10s %12s %10s %9s\n", "Algorithm", "Waiting", "Turnaround", "Response", "Switches");
    for (int p = 0; p < 5; p++)
        printf("%-12s %7d.%02d %9d.%02d %7d.%02d %9d\n", names[p],
               results[p][0] / 100, results[p][0] % 100, results[p][1] / 100, results[p][1] % 100,
               results[p][2] / 100, results[p][2] % 100, results[p][3]);
    return 0;
}
