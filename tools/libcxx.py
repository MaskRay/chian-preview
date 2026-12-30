#!/usr/bin/env python3
"""Runs the tests of libc++ for the standard library with lamvil and the installed libstdc++.

  libcxx.py --suite LIBCXX/test --llvm BIN --work DIR [--lamvil PROGRAM] [--filter REGEX] [--every N] [-j N] -- FLAGS...

A test counts if it passes with clang at -O0; DIR keeps which ones do. Prints the failures by reason.
"""
import argparse
import collections
import concurrent.futures
import glob
import json
import os
import re
import resource
import shutil
import subprocess
import sys


def run(command, seconds, cwd):
    """Returns the exit code, or "timeout", and what it wrote to stderr."""
    limit = lambda: resource.setrlimit(resource.RLIMIT_AS, (8 << 30, 8 << 30))
    try:
        r = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                           timeout=seconds, cwd=cwd, env={**os.environ, "TMPDIR": cwd}, preexec_fn=limit)
    except subprocess.TimeoutExpired:
        return "timeout", ""
    return r.returncode, r.stderr.decode(errors="replace")


def execute(a, compiler, flags, path):
    """Returns "" or the reason of the failure."""
    own = f"{a.work}/{os.path.basename(compiler[0])}/" + os.path.relpath(path, a.suite).replace("/", "_")
    only_compiles = ".compile." in path
    shutil.rmtree(own, ignore_errors=True)
    os.makedirs(own)
    try:
        code, err = run([*compiler, "-w", f"-I{a.suite}/support", "-D_LIBCPP_HAS_NO_PRAGMA_SYSTEM_HEADER", *flags,
                         "-c", path, "-o", own + "/a.o"], 100, own)
        if code:
            errors = [l for l in err.splitlines() if "error" in l or "ssert" in l]
            return "compiler: " + (errors[0] if errors else f"exit code {code}")
        if only_compiles:
            return ""
        code, err = run([f"{a.llvm}/clang++", own + "/a.o", "-o", own + "/a", "-latomic", "-ltbb"], 100, own)
        if code:
            return "linker: " + next((l for l in err.splitlines() if "error" in l), "")
        code, err = run([own + "/a"], 30, own)
        return f"run: exit code {code} {err.strip()[-160:]}" if code else ""
    finally:
        shutil.rmtree(own, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--suite", required=True)
    ap.add_argument("--llvm", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--lamvil", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/out/rel/bin/lamvil++")
    ap.add_argument("--std", default="c++23")
    ap.add_argument("--filter", default="")
    ap.add_argument("--every", type=int, default=1)
    ap.add_argument("-j", type=int, default=16)
    ap.add_argument("flags", nargs="*")
    a = ap.parse_args()
    os.makedirs(a.work, exist_ok=True)
    cache = f"{a.work}/{a.std}.json"
    reference = json.load(open(cache)) if os.path.exists(cache) else {}
    paths = sorted(p for p in glob.glob(a.suite + "/std/**/*.pass.cpp", recursive=True) if re.search(a.filter, p))
    paths = paths[::a.every]

    def one(path):
        name, std = os.path.relpath(path, a.suite), "-std=" + a.std
        if name not in reference:
            reference[name] = execute(a, [a.llvm + "/clang++"], [std, "-O0"], path)
        return name, None if reference[name] else execute(a, [a.lamvil, "-fno-clang"], [std, *a.flags], path)

    counted, reasons = 0, collections.defaultdict(list)
    with concurrent.futures.ThreadPoolExecutor(a.j) as pool:
        for name, why in pool.map(one, paths):
            counted += why is not None
            if why:
                reasons[re.sub(r"'[^']*'|0x\w+|/\S+", "'X'", why)[:150]].append((name, why))
    json.dump(reference, open(cache, "w"), indent=0, sort_keys=True)
    for _, tests in sorted(reasons.items(), key=lambda r: -len(r[1])):
        print(f"{len(tests):4} {tests[0][1]} | {tests[0][0]}")
    print(f"{counted} tests of {len(paths)}, {sum(map(len, reasons.values()))} fail")
    return bool(reasons)


if __name__ == "__main__":
    sys.exit(main())
