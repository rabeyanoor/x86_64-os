import re
from harness import Machine, check


def run():
    m = Machine(smp=4)
    try:
        if not check("smp: boot with 4 cores", m.boot()):
            return
        check("smp: all 4 cores come online", re.search(r"\[OK\] CPU cores: 4 online", m.log()), m.log()[-1500:])
        check("smp: no core fails to start", "did not start" not in m.log())
        out = m.output("sysinfo")
        check("smp: sysinfo reports 4 cores", "CPU Cores: 4" in out, out)
        out = m.output("cores bench 4 1000", 300)
        found = re.search(r"1 job (\d+) ms, 4 jobs (\d+) ms", out)
        check("smp: the parallel benchmark finishes", found, out)
        busy = [int(x) for x in re.findall(r"core \d+: busy (\d+) ms", out)]
        check("smp: user programs run on at least 3 cores", len([b for b in busy[1:] if b > 200]) >= 2, out)
        if found:
            one, four = int(found.group(1)), int(found.group(2))
            check("smp: 4 jobs on 4 cores beat 4 jobs in a row", four < one * 4 * 0.75, out)
        out = m.output("forktest", 60)
        check("smp: fork and wait work across cores", "fork" in out and "PANIC" not in m.log(), out)
        out = m.output("threads", 60)
        check("smp: user threads work across cores", "PANIC" not in m.log() and "EXCEPTION" not in m.log(), out)
        out = m.output("futextest", 60)
        check("smp: futexes work across cores", "PANIC" not in m.log(), out)
        out = m.output("echo still alive")
        check("smp: the shell still answers", "still alive" in out, out)
    finally:
        m.stop()
