#!/usr/bin/env python3
"""Compare the objects that two front ends make of a fixed set of C++ files.

  corpus.py baseline ORACLE            hash the objects of ORACLE; it decides which files count
  corpus.py check BIN [-x FLAG] [-f REGEX] [-v]
                                       compile them with BIN; count identical objects and first errors;
                                       "renumbered" ones only have other numbers in names like $_1 and .L.str.1

$LAMVIL_CORPUS has the sources, copied so that they do not change:
llvm/{include,lib/{Support,IR,Analysis,Transforms}}, build/{include,lib} with what LLVM generates, third-party and
ts/{Bullet,...}.
The headers of the system are not copied: make the baseline again after an update of them.
"""
import argparse
import collections
import concurrent.futures
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import time

ROOT = os.environ.get("LAMVIL_CORPUS") or sys.exit("LAMVIL_CORPUS is not set: the directory with the sources")
BASELINE = os.path.join(ROOT, "baseline.json")
SEVEN_ZIP = ("-DUNICODE -D_UNICODE -D_FILE_OFFSET_BITS=64 -D_LARGEFILE_SOURCE -D_REENTRANT -DENV_UNIX "
             "-DBREAK_HANDLER -D_7ZIP_LARGE_PAGES -pthread -Wno-error=narrowing").split()


def files():
    """All sources with their options."""
    llvm = ["-std=c++17", "-fno-exceptions", "-fno-rtti", "-DNDEBUG", "-D__STDC_CONSTANT_MACROS",
            "-D__STDC_FORMAT_MACROS", "-D__STDC_LIMIT_MACROS", f"-I{ROOT}/build/include", f"-I{ROOT}/llvm/include",
            f"-I{ROOT}/third-party/siphash/include"]
    zip_dir = f"{ROOT}/ts/7zip"
    options = {
        "ts/Bullet": ["-std=gnu++17", "-Wno-narrowing", f"-I{ROOT}/ts/Bullet/include", "-DNO_TIME"],
        "ts/tramp3d-v4": ["-std=gnu++14", "-fno-exceptions"],
        "ts/kimwitu++": ["-std=gnu++14", f"-I{ROOT}/ts/kimwitu++", "-DYYDEBUG=1"],
        "ts/7zip": SEVEN_ZIP + [f"-I{zip_dir}/{d}" for d in ("C", "CPP/myWindows", "CPP/include_windows", "CPP")],
        "llvm/lib": llvm,
    }
    for top, args in options.items():
        for d, _, names in sorted(os.walk(os.path.join(ROOT, top))):
            for n in sorted(names):
                if n.endswith((".cpp", ".cc")):
                    extra = [f"-I{d}", f"-I{d.replace('/llvm/lib', '/build/lib')}"] if top == "llvm/lib" else []
                    yield os.path.relpath(os.path.join(d, n), ROOT), args + extra


def renumbered(data):
    """The hash of the ELF object with the numbers of private names given again, in the order of the symbols."""
    known = {}

    def number(match):
        kind = match[1] or match[2]
        return kind + b"%d" % known.setdefault((kind, match[3]), len(known))

    def name(table, at):
        s = table[at:table.index(b"\0", at)]
        return re.sub(rb"(?:\d*(\$_e?)|(^\.L\.str\.))(\d+)", number, s) if b"$_" in s or s.startswith(b".L.str.") else s

    offset, count = struct.unpack_from("<Q", data, 40)[0], struct.unpack_from("<H", data, 60)[0]
    names_at = struct.unpack_from("<H", data, 62)[0]
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, offset + 64 * i) for i in range(count)]
    contents = [b"" if s[1] == 8 else data[s[4]:s[4] + s[5]] for s in sections]
    h = hashlib.sha256()
    for s, content in zip(sections, contents):
        if s[1] == 2:
            for n, *rest in struct.iter_unpack("<IBBHQQ", content):
                h.update(name(contents[s[6]], n) + repr(rest).encode())
    for s, content in zip(sections, contents):
        # The place in the file, and the size of the table of names, follow from the names.
        h.update(name(contents[names_at], s[0]) + repr((s[1:4], s[1] != 3 and s[5], s[6:])).encode())
        h.update(content if s[1] not in (2, 3) else b"")
    return h.hexdigest()


def compile_one(job):
    """Returns the hashes of the object, the second one only if the first is not the known one, or why there is none."""
    binary, flags, name, args, limit, tmp, known = job
    out = os.path.join(tmp, name.replace("/", "_") + ".o")
    cmd = [binary, "-fno-clang", "-O0", "-w", *flags, *args, "-c", os.path.join(ROOT, name), "-o", out]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=limit)
    except subprocess.TimeoutExpired:
        return name, None, f"timeout after {limit} s"
    if r.returncode < 0 or r.returncode >= 128:
        return name, None, f"crash {r.returncode}: " + r.stderr[-160:].strip().replace("\n", " ")
    if r.returncode or not os.path.exists(out):
        lines = r.stderr.strip().splitlines()
        return name, None, next((l for l in lines if "error" in l), lines[0] if lines else "no message")
    with open(out, "rb") as f:
        data = f.read()
    digest = [hashlib.sha256(data).hexdigest()]
    if digest != known[:1]:
        digest.append(renumbered(data))
    os.unlink(out)
    return name, digest, ""


def run(binary, flags, jobs, limit, num_workers, known={}):
    with tempfile.TemporaryDirectory(dir="/dev/shm") as tmp:
        with concurrent.futures.ThreadPoolExecutor(num_workers) as pool:
            yield from pool.map(compile_one, [(binary, flags, n, a, limit, tmp, known.get(n, [])) for n, a in jobs])


def general(message):
    """The error without its place and what it names."""
    message = re.sub(r"^\S+:\d+:\d+: ", "", message)
    return re.sub(r"'[^']*'", "'*'", message)[:150]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("command", choices=("baseline", "check"))
    p.add_argument("binary")
    p.add_argument("-x", "--flag", action="append", default=[], help="another option for BIN, as -x=-O2")
    p.add_argument("-f", "--filter", default="", help="only files whose name has the expression")
    p.add_argument("-v", "--verbose", action="store_true", help="one line for each file that is not identical")
    p.add_argument("-j", type=int, default=max(1, (os.cpu_count() or 4) - 4))
    p.add_argument("--limit", type=float, default=20, help="seconds for one file")
    a = p.parse_args()
    binary = os.path.abspath(a.binary)
    start = time.time()
    if a.command == "baseline":
        known, refused = {}, collections.Counter()
        for name, digest, error in run(binary, a.flag, list(files()), a.limit, a.j):
            if digest:
                known[name] = digest
            else:
                refused[general(error)] += 1
        with open(BASELINE, "w") as f:
            json.dump(known, f, indent=0, sort_keys=True)
        print(f"{len(known)} files, {sum(refused.values())} left out, {time.time() - start:.1f} s")
        for error, n in refused.most_common():
            print(f"{n:5} {error}")
        return 0
    with open(BASELINE) as f:
        known = json.load(f)
    jobs = [(n, args) for n, args in files() if n in known and re.search(a.filter, n)]
    counts, errors, example = collections.Counter(), collections.Counter(), {}
    for name, digest, error in run(binary, a.flag, jobs, a.limit, a.j, known):
        if digest:
            kind = "identical" if digest[0] == known[name][0] else "renumbered" if digest[1] == known[name][1] else \
                "different"
        else:
            kind = error.split()[0] if error.startswith(("crash", "timeout")) else "error"
        counts[kind] += 1
        if kind not in ("identical", "renumbered", "different"):
            errors[general(error)] += 1
            example.setdefault(general(error), f"{name}: {error[-200:]}")
        if a.verbose and kind != "identical":
            print(f"{kind:10} {name} {error}")
    print(", ".join(f"{n} {kind}" for kind, n in counts.most_common()), f"of {len(jobs)}, {time.time() - start:.1f} s")
    for error, n in errors.most_common(15):
        print(f"{n:5} {error}\n      {example[error]}")
    return counts["identical"] != len(jobs)


if __name__ == "__main__":
    sys.exit(main())
