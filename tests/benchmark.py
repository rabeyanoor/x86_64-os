#!/usr/bin/env python3
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import harness

LABELS = {
    "boot_to_init": "Boot time (kmain to first process)",
    "syscall_latency": "System call (getpid)",
    "context_switch": "Context switch (yield ping-pong)",
    "malloc_free": "Memory allocation (malloc + free)",
    "page_fault": "Demand-paging page fault",
    "fork_exit_wait": "fork + exit + wait",
    "ramfs_write": "File write, tmpfs (1 MB)",
    "ramfs_read": "File read, tmpfs (1 MB)",
    "disk_write": "File write, FAT32 disk (256 KB)",
    "disk_read": "File read, FAT32 disk (256 KB)",
    "rr_avg_waiting": "Round Robin average waiting time (4 jobs)",
    "rr_avg_turnaround": "Round Robin average turnaround time (4 jobs)",
    "rr_avg_response": "Round Robin average response time (4 jobs)",
    "idle_cpu_usage": "CPU usage while idle",
}


def one_run(disk):
    m = harness.Machine(disk=disk)
    try:
        if not m.boot():
            return {}
        out = m.output("bench", 180)
        return {k: (int(v), u) for k, v, u in re.findall(r"BENCH (\w+)\s+(\d+) (\S+)", out)}
    finally:
        m.stop()


def main():
    runs = int(sys.argv[1]) if len(sys.argv) > 1 else 3
    folder = tempfile.mkdtemp(prefix="x86_64-os-bench-")
    disk = os.path.join(folder, "disk.img")
    if not harness.make_disk(disk):
        disk = None
    samples = {}
    for i in range(runs):
        print("run %d/%d" % (i + 1, runs))
        for key, (value, unit) in one_run(disk).items():
            samples.setdefault(key, ([], unit))[0].append(value)
    shutil.rmtree(folder, ignore_errors=True)
    lines = ["| Metric | Mean | Min | Max | Unit |", "| --- | ---: | ---: | ---: | --- |"]
    for key, label in LABELS.items():
        if key not in samples:
            continue
        values, unit = samples[key]
        lines.append("| %s | %d | %d | %d | %s |" % (label, sum(values) // len(values), min(values), max(values), unit))
    table = "\n".join(lines)
    print(table)
    qemu = subprocess.run([harness.QEMU, "--version"], capture_output=True, text=True).stdout.splitlines()
    with open(os.path.join(os.path.dirname(HERE), "build", "benchmarks.md"), "w") as f:
        f.write("# Benchmarks\n\n")
        f.write("Measured with `make bench`: %d boots of the same ISO, each running the `bench` program.\n\n" % runs)
        f.write("Configuration: %s, `-M q35 -m 512M`, TCG (no KVM), 64 MB FAT32 virtio disk.\n" % (qemu[0] if qemu else "QEMU"))
        f.write("TCG emulates every instruction in software, so absolute numbers are much slower than real\n")
        f.write("hardware or KVM. Compare runs on the same machine, not single numbers.\n\n")
        f.write(table + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
