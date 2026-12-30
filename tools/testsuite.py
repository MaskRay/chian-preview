#!/usr/bin/env python3
"""Build parts of llvm-test-suite with a compiler, run them and check the output.

  testsuite.py --suite LLVM_TEST_SUITE --llvm BIN --work DIR [--cc CC] [-j N]
               [--dirs CTMark,SingleSource] [--no-run] FLAGS...

CC is lamvil of out/rel by default; its C++ compiler is CC++. FLAGS, such as -O2,
replace those of the suite's release build. DIR is deleted first. Prints the
programs that fail, and what lamvil left to LLVM or clang. BIN has llvm-size.
"""
import argparse
import collections
import json
import os
import resource
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# At -O2 these want folds that the passes lack; all but the last call an
# undefined function where clang finds dead code.
KNOWN = {f"GCC-C-execute-{t}.test" for t in (
    "20020720-1", "20041114-1", "compare-3", "shiftopt-1", "ieee-compare-fp-3", "ieee-fp-cmp-6")}
KNOWN.add("shr.test")  # It shifts by 73 bits, which is undefined.
KNOWN |= {f"GCC-C-execute-{t}.test" for t in (
    "20010119-1", "20030125-1", "20030216-1", "920612-1", "pure-1")} if "-O1" in sys.argv else set()


def limit():
    if "/asan/" not in " ".join(sys.argv):  # ASan reserves terabytes.
        resource.setrlimit(resource.RLIMIT_AS, (12 << 30, 12 << 30))
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def run(cmd, log):
    with open(log, "w") as f:
        return subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, preexec_fn=limit).returncode


def print_stats(path):
    counts, files = collections.Counter(), set()
    if not os.path.exists(path):
        return
    for line in open(path):
        name, kind, what, n = line.rstrip("\n").split("\t")
        if kind == "stats":
            counts[what] += int(n)
            files.add(name)
    functions = counts.pop("functions", 0)
    print(f"{len(files)} files, {functions} functions")
    for what, n in counts.most_common():
        share = "" if what.startswith("file: ") or not functions else f" {100 * n / functions:.3f}%"
        print(f"  {n:7} {what}{share}")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--suite", required=True)
    p.add_argument("--llvm", required=True)
    p.add_argument("--work", required=True)
    p.add_argument("--cc", default=ROOT + "/out/rel/bin/lamvil")
    p.add_argument("--dirs", default="CTMark")
    p.add_argument("--no-run", action="store_true")
    p.add_argument("-j", default="16")
    a, flags = p.parse_known_args()

    shutil.rmtree(a.work, ignore_errors=True)
    os.makedirs(a.work)
    report = a.work + "/report.tsv"
    if os.path.basename(a.cc) == "lamvil":
        flags += ["-stats", "-time", "-report=" + report]
    release = " ".join([*flags, "-DNDEBUG"])
    if run(["cmake", "-G", "Ninja", "-S", a.suite, "-B", a.work + "/build", "-DCMAKE_C_COMPILER=" + a.cc,
            "-DCMAKE_CXX_COMPILER=" + a.cc + "++", "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_C_FLAGS_RELEASE=" + release,
            "-DCMAKE_CXX_FLAGS_RELEASE=" + release, "-DTEST_SUITE_SUBDIRS=" + a.dirs.replace(",", ";"),
            "-DTEST_SUITE_LLVM_SIZE=" + a.llvm + "/llvm-size"], a.work + "/cmake.log"):
        sys.exit("cmake failed: " + a.work + "/cmake.log")
    if os.path.exists(report):
        os.remove(report)  # That of cmake's checks.
    # Programs that do not build show up as failed tests.
    if run(["ninja", "-k", "0", "-j", a.j, "-C", a.work + "/build"], a.work + "/ninja.log"):
        print("some programs do not build: " + a.work + "/ninja.log")
    print_stats(report)
    if a.no_run:
        return
    results = a.work + "/results.json"
    run(["/usr/bin/lit", "-q", "-j", a.j, "--timeout", "240", "-o", results, a.work + "/build"], a.work + "/lit.log")
    tests = json.load(open(results))["tests"]
    print(dict(collections.Counter(t["code"] for t in tests)))
    failed = sorted(t["name"] for t in tests if t["code"] not in ("PASS", "XFAIL", "UNSUPPORTED"))
    unknown = [name for name in failed if os.path.basename(name) not in KNOWN]
    print(f"{len(failed) - len(unknown)} known failures, {len(unknown)} others")
    for name in unknown:
        print("  " + name)
    sys.exit(bool(unknown))


if __name__ == "__main__":
    main()
