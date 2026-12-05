import re
from harness import Machine, check

JOBS = [(10, 0, 2), (5, 0, 3), (8, 0, 1)]


def simulate(policy, jobs, quantum=2):
    n = len(jobs)
    rem = [b for b, _, _ in jobs]
    start = [-1] * n
    finish = [0] * n
    level = [0] * n
    used = [0] * n
    queue = []
    cur, done, t, last, switches = -1, 0, 0, -1, 0

    def best():
        if not queue:
            return -1
        b = 0
        for k in range(1, len(queue)):
            x, y = queue[k], queue[b]
            if (policy == "sjf" and jobs[x][0] < jobs[y][0]) or \
               (policy == "priority" and jobs[x][2] < jobs[y][2]) or \
               (policy == "mlfq" and level[x] < level[y]):
                b = k
        return b

    while done < n and t < 512:
        for i in range(n):
            if jobs[i][1] == t:
                queue.append(i)
        if cur >= 0:
            sl = quantum << level[cur] if policy == "mlfq" else quantum
            expired = policy in ("rr", "mlfq") and used[cur] >= sl
            b = best()
            preempt = b >= 0 and ((policy == "priority" and jobs[queue[b]][2] < jobs[cur][2]) or
                                  (policy == "mlfq" and level[queue[b]] < level[cur]))
            if expired or preempt:
                if expired and policy == "mlfq" and level[cur] < 2:
                    level[cur] += 1
                used[cur] = 0
                queue.append(cur)
                cur = -1
        if cur < 0:
            b = (0 if queue else -1) if policy in ("fcfs", "rr") else best()
            if b >= 0:
                cur = queue.pop(b)
        if cur < 0:
            t += 1
            continue
        if last >= 0 and last != cur:
            switches += 1
        last = cur
        if start[cur] < 0:
            start[cur] = t
        t += 1
        rem[cur] -= 1
        used[cur] += 1
        if rem[cur] == 0:
            finish[cur] = t
            used[cur] = 0
            cur = -1
            done += 1
    wait = sum(finish[i] - jobs[i][1] - jobs[i][0] for i in range(n)) * 100 // n
    tat = sum(finish[i] - jobs[i][1] for i in range(n)) * 100 // n
    resp = sum(start[i] - jobs[i][1] for i in range(n)) * 100 // n
    return wait, tat, resp, switches


def fmt(v):
    return "%d.%02d" % (v // 100, v % 100)


def run():
    m = Machine(smp=1)
    try:
        if not check("scheduler: boot", m.boot()):
            return
        out = m.output("schedsim", 60)
        names = {"fcfs": "FCFS", "sjf": "SJF", "priority": "Priority", "rr": "Round Robin", "mlfq": "MLFQ"}
        for key, label in names.items():
            w, t, r, s = simulate(key, JOBS)
            row = re.search(r"^%s\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+(\d+)" % re.escape(label), out, re.M)
            ok = row is not None and row.groups() == (fmt(w), fmt(t), fmt(r), str(s))
            check("scheduler: simulator %s matches the reference (wait %s, turnaround %s)" % (label, fmt(w), fmt(t)),
                  ok, row.group(0) if row else out[-300:])
        check("scheduler: simulator draws a Gantt chart", "Gantt: | P1 0-10 | P2 10-15 | P3 15-23 |" in out, out)
        out = m.output("schedsim -q 4 6 3:2 9:4", 60)
        check("scheduler: simulator accepts custom jobs, arrivals and quantum",
              "time quantum 4 ms" in out and "P3       9      4" in out, out)

        out = m.output("schedtest", 120)
        for name in ["round robin shares the CPU fairly", "timer interrupts cause context switches",
                     "a CPU-bound process is READY or RUNNING", "a sleeping process is BLOCKED",
                     "an exited process stays TERMINATED", "wait returns the exit code",
                     "after wait the process is gone", "priority scheduling favours the higher priority",
                     "FCFS runs each job to completion", "MLFQ keeps interactive work responsive",
                     "SJF policy runs jobs to completion"]:
            check("scheduler: kernel " + name, re.search(r"PASS  " + re.escape(name), out), out)

        out = m.output("sched mlfq 20")
        check("scheduler: policy and quantum can be changed", "Scheduler: MLFQ, quantum 20 ms" in out, out)
        out = m.output("schedinfo")
        check("scheduler: schedinfo reports the metrics",
              all(k in out for k in ["Scheduler:          MLFQ", "Context switches:", "CPU Utilization:",
                                    "Average Waiting Time:", "Average Turnaround Time:", "Average Response Time:"]), out)
        m.output("sched rr 10")
        out = m.output("nice 1 0")
        check("scheduler: a user cannot raise another user's priority", "operation not permitted" in out, out)
    finally:
        m.stop()
