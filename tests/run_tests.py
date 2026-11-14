#!/usr/bin/env python3
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import harness

SUITES = ["integration", "memory", "scheduler", "filesystem", "syscall"]


def load(path):
    spec = importlib.util.spec_from_file_location(os.path.basename(path)[:-3], path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    if not os.path.exists(harness.ISO):
        print("x86_64-os.iso not found; run make first")
        return 2
    wanted = sys.argv[1:] or SUITES
    started = time.time()
    for suite in SUITES:
        if suite not in wanted:
            continue
        folder = os.path.join(HERE, suite)
        for name in sorted(os.listdir(folder)):
            if name.startswith("test_") and name.endswith(".py"):
                print("\n== %s/%s ==" % (suite, name))
                load(os.path.join(folder, name)).run()
    passed = sum(1 for _, ok in harness.results if ok)
    print("\n%d/%d tests passed in %d s" % (passed, len(harness.results), time.time() - started))
    return 0 if passed == len(harness.results) else 1


if __name__ == "__main__":
    sys.exit(main())
