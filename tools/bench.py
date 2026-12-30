#!/usr/bin/env python3
"""Compare compile time, run time and .text of clang and lamvil on one P-core.

  bench.py --suite LLVM_TEST_SUITE --build DIR --llvm BIN [--lamvil LAMVIL]
           [--work DIR] [--runs N] [--cpu N]

Prints user+sys ms: the minimum of N runs, which are interleaved. Run it under
the exclusive lock. DIR is a build of the suite by testsuite.py; the programs run
there, as SQLite's input is generated.
"""
import argparse
import collections
import os
import resource
import subprocess
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SQLITE = ("-DHAVE_UNISTD_H=1 -DSQLITE_OMIT_LOAD_EXTENSION=1 -DSQLITE_THREADSAFE=0").split()
# Program: directory in CTMark, sources, flags, arguments, input.
PROGRAMS = {
    "tramp3d-v4": (["tramp3d-v4.cpp"], ["-std=gnu++14", "-fno-exceptions"],
                   "--cartvis 1.0 0.0 --rhomin 1e-8 -n 10 --domain 32 32 32".split(), None),
    "sqlite3": (["sqlite3.c", "shell.c"], ["-std=gnu17", *SQLITE], ["-init", "sqlite3rc", ":memory:"], "commands"),
}
ARMS = [("clang", "-O0"), ("clang", "-O2"), ("lamvil", "-O0"), ("lamvil", "-O1"), ("lamvil", "-O2")]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--suite", required=True)
    p.add_argument("--build", required=True)
    p.add_argument("--llvm", required=True)
    p.add_argument("--lamvil", default=ROOT + "/out/rel/bin/lamvil")
    p.add_argument("--work")
    p.add_argument("--runs", type=int, default=2)
    p.add_argument("--cpu", type=int, default=4)
    a = p.parse_args()
    os.sched_setaffinity(0, {a.cpu})
    work = a.work or tempfile.mkdtemp()
    os.makedirs(work, exist_ok=True)

    def ms(cmd, **kw):
        before = resource.getrusage(resource.RUSAGE_CHILDREN)
        subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True, timeout=120, **kw)
        after = resource.getrusage(resource.RUSAGE_CHILDREN)
        return 1e3 * (after.ru_utime + after.ru_stime - before.ru_utime - before.ru_stime)

    print(f"{'':26}{'compile':>9}{'run':>9}{'.text':>9}   phases of lamvil")
    for program, (sources, flags, args, stdin) in PROGRAMS.items():
        src, cwd = (f"{d}/CTMark/{program}" for d in (a.suite, a.build))
        best = collections.defaultdict(lambda: float("inf"))
        phases = collections.defaultdict(lambda: float("inf"))
        for n in range(a.runs):
            for arm in ARMS:
                exe = f"{work}/{program}{'-'.join(arm)}"
                cxx = "++" if sources[0].endswith("cpp") else ""
                cc = (a.llvm + "/clang" if arm[0] == "clang" else a.lamvil) + cxx
                report = work + "/report"
                own = ["-time", "-report=" + report] if arm[0] == "lamvil" else []
                total = 0
                for s in sources:
                    total += ms([cc, "-w", arm[1], *flags, *own, "-c", f"{src}/{s}", "-o", f"{exe}-{s}.o"])
                best[arm, "compile"] = min(best[arm, "compile"], total)
                if own:
                    times = collections.Counter()
                    for line in open(report):
                        times[line.split("\t")[2]] += float(line.split("\t")[3])
                    os.remove(report)
                    for k, v in times.items():
                        phases[arm, k] = min(phases[arm, k], v)
                subprocess.run([a.llvm + "/clang" + cxx, *(f"{exe}-{s}.o" for s in sources), "-lm", "-o", exe], check=True)
            for arm in ARMS:
                if n and arm[1] == "-O0":
                    continue  # They take seconds; one run is enough.
                with open(f"{cwd}/{stdin}" if stdin else os.devnull) as f:
                    t = ms([f"{work}/{program}{'-'.join(arm)}", *args], cwd=cwd, stdin=f)
                best[arm, "run"] = min(best[arm, "run"], t)
        for arm in ARMS:
            text = 0
            for s in sources:
                size = subprocess.run([a.llvm + "/llvm-size", f"{work}/{program}{'-'.join(arm)}-{s}.o"], capture_output=True, text=True, check=True)
                text += int(size.stdout.splitlines()[1].split()[0])
            split = ", ".join(f"{k} {v:.0f}" for (x, k), v in phases.items() if x == arm)
            print(f"{program:12}{' '.join(arm):14}{best[arm, 'compile']:9.0f}{best[arm, 'run']:9.0f}{text >> 10:8}K   {split}")


if __name__ == "__main__":
    main()
