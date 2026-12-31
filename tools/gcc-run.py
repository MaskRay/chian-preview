#!/usr/bin/env python3
"""Run the tests of GCC that check themselves, and compare with clang.

  gcc-run.py --llvm BIN --work DIR [--cxx CXX] [-O LEVELS] [-j N] [-v] PATH... [-- FLAGS...]

PATH is a test, or a directory with tests; those with "dg-do run" count. FLAGS, such as -std=c++20, go to both
compilers, and so do the -D, -f and -O options of the test itself. A test counts if the program of clang exits with 0;
that of CXX has to do the same with the same output at each of LEVELS (0,2). CXX is lamvil++ of out/rel by default and
gets -fno-clang. Prints a line for each failure and exits with 1 if there are any.
"""
import argparse
import collections
import concurrent.futures
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OPTIONS = re.compile(r'dg-(?:additional-)?options\s+"([^"]*)"')


def run(command, limit):
    try:
        r = subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=limit)
        # Addresses differ from run to run.
        return r.returncode, re.sub(r"0x[0-9a-f]{6,}", "0x...", r.stdout), r.stderr
    except subprocess.TimeoutExpired:
        return "timeout", "", ""


def why(err):
    lines = [l for l in err.splitlines() if "error" in l or "Assertion" in l]
    return re.sub(r"^\S+?: ((fatal )?error: )(\S+: )?", "", lines[0] if lines else err[-200:].strip())


def check(path, a):
    text = path.read_text(errors="replace")
    own = [o for m in OPTIONS.findall(text) for o in m.split() if re.match(r"-[DfO]", o) and o != "-fcoroutines"]
    flags = [*own, *a.flags, "-w", "-I", str(path.parent)]
    clang = f"{a.llvm}/clang++"
    out = f"{a.work}/{path.parent.name}-{path.stem}"
    code, _, err = run([clang, *flags, str(path), "-o", out + ".ref"], 120)
    if code:
        return [("clang refuses", "")]
    expected = run([out + ".ref"], 20)
    if expected[0]:
        return [("clang's program fails", "")]
    results = []
    for level in a.levels.split(","):
        # The level comes last: some tests have one.
        code, _, err = run([a.cxx, "-fno-clang", *flags, "-O" + level, "-c", str(path), "-o", f"{out}{level}.o"], 120)
        if code:
            results.append(("refused" if code == 1 else "compiler crash", f"-O{level}: {why(err)}"))
            continue
        code, _, err = run([clang, f"{out}{level}.o", "-o", f"{out}{level}"], 120)
        if code:
            results.append(("link error", f"-O{level}: {why(err)}"))
            continue
        got = run([f"{out}{level}"], 20)
        results.append(("ok", "") if got[:2] == expected[:2] else ("wrong", f"-O{level}: exit code {got[0]}"))
    return results


def main():
    argv = sys.argv[1:]
    at = argv.index("--") if "--" in argv else len(argv)
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--llvm", required=True)
    p.add_argument("--work", required=True)
    p.add_argument("--cxx", default=str(ROOT / "out/rel/bin/lamvil++"))
    p.add_argument("-O", dest="levels", default="0,2")
    p.add_argument("-j", type=int, default=16)
    p.add_argument("-v", action="store_true", help="also name the tests that do not count")
    p.add_argument("paths", nargs="+", type=Path)
    a = p.parse_args(argv[:at])
    a.flags = argv[at + 1:]
    os.makedirs(a.work, exist_ok=True)
    files = sorted(f for q in a.paths for f in (q.rglob("*.C") if q.is_dir() else [q]))
    files = [f for f in files if re.search(r"dg-do\s+run", f.read_text(errors="replace"))]
    counts, reasons = collections.Counter(), collections.Counter()
    with concurrent.futures.ThreadPoolExecutor(a.j) as pool:
        for f, results in zip(files, pool.map(lambda f: check(f, a), files)):
            for kind, detail in results:
                counts[kind] += 1
                if kind == "refused":
                    reasons[detail.split(": ", 1)[1]] += 1
                if kind != "ok" and (a.v or not kind.startswith("clang")):
                    print(f"{f.name}: {kind} {detail}")
    print(f"{len(files)} tests:", ", ".join(f"{n} {k}" for k, n in counts.most_common()))
    for reason, n in reasons.most_common(10):
        print(f"  {n:5} {reason}")
    sys.exit(any(n for k, n in counts.items() if k != "ok" and not k.startswith("clang")))


if __name__ == "__main__":
    main()
