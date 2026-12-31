#!/usr/bin/env python3
"""Compile C and C++ files with clang and with lamvil and say what differs.

  compare-clang.py --llvm BIN --cc 'LAMVIL++ -fno-clang' [--run] [-j N] [--every N] CORPUS... [-- FLAGS...]

CORPUS: files, directories, or a compile_commands.json, whose flags -D, -I, -std= and the like are kept. One line for
each file that differs, sorted, so that the results for two compilers can be compared with diff:

  crash, refused, accepted, unsupported: by lamvil, unlike clang
  lines    both refuse the file, and lamvil's first error is on a line without one of clang's
  mangled  a function or variable has the same demangled name but another symbol
  names    a symbol that only one of the objects defines or uses, such as another overload or instance
  weak     an inline function or instance that only one of the objects defines, and nothing uses from outside
  output   the programs behave differently (--run)

What the compilers do differently on purpose is left out, see EXPECTED.

--cache FILE keeps what clang does with each file, and the verdict with the hash of lamvil's object. Files that are
included are not in the keys: delete it when headers change.
"""
import argparse
import collections
import concurrent.futures
import hashlib
import json
import os
import re
import resource
import shlex
import shutil
import subprocess
import tempfile

# Tables and thunks, helpers of the implementations, lambdas, and what only optimization or exceptions need.
EXPECTED = re.compile(
    r"^_ZTh|^_ZTv|^_ZTc|^_ZT[VTSICHW]|^_ZGV|^_GLOBAL_|^__cxx_global|^__clang_call|^__cxa_|^__gxx_|^_Unwind"
    r"|^_ZSt9terminatev|^mem(cpy|set|move|cmp)$|^__stack_chk|^_GLOBAL_OFFSET|^__dso_handle|^DW\.ref|^__tls_get_addr"
    r"|^__array_destructor|is_constant_evaluated|^atexit$|^__const|U[lt][^ ]*_")
INHERITED = re.compile(r"CI[12]")
KEPT = re.compile(r"-(I|D|U|std=|f(no-)?(exceptions|rtti|char8_t|signed-char|PIC|pic|PIE|pie|delayed-template))")
ERROR = re.compile(r"^(\S+?):(\d+):\d+: (?:fatal )?error: (.*)", re.M)


def run(command, cwd=None, timeout=60):
    def limit():
        resource.setrlimit(resource.RLIMIT_AS, (3 << 30, 3 << 30))
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))

    try:
        p = subprocess.run(command, cwd=cwd, capture_output=True, stdin=subprocess.DEVNULL, timeout=timeout,
                           preexec_fn=limit, text=True, errors="replace")
        return p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired:
        return None, "", "timeout"


def entries_of(corpus):
    """(file, directory, flags) for each file."""
    for path in corpus:
        if path.endswith(".json"):
            for c in json.load(open(path)):
                words = shlex.split(c["command"]) if "command" in c else c["arguments"]
                flags = [w for w in words if KEPT.match(w)]
                flags += [x for i, w in enumerate(words) if w == "-isystem" for x in (w, words[i + 1])]
                if c["file"].endswith((".c", ".cpp", ".cc")):
                    yield c["file"], c["directory"], flags
        elif os.path.isdir(path):
            for d, _, files in os.walk(path):
                yield from ((os.path.join(d, f), None, []) for f in files if f.endswith((".c", ".C", ".cpp", ".cc")))
        else:
            yield path, None, []


class Comparison:
    def __init__(self, a, flags):
        self.a, self.flags = a, flags
        self.clang = [a.llvm + "/clang++"]
        self.own = shlex.split(a.cc)
        find = lambda *names: next(p for n in names if (p := shutil.which(n, path=a.llvm) or shutil.which(n)))
        self.nm, self.cxxfilt = find("llvm-nm", "nm"), find("llvm-cxxfilt", "c++filt")
        self.version = run([*self.clang, "--version"])[1] + open(__file__).read()
        self.cache = json.load(open(a.cache)) if a.cache and os.path.exists(a.cache) else {}
        self.used = {}

    def compile(self, cc, entry, flags, out):
        # clang++ reads a .c file as C++, lamvil++ does not.
        language = ["-x", "c++"] if entry[0].endswith(".c") else []
        code, _, err = run([*cc, "-w", "-O0", "-ferror-limit=0", *flags, *language, "-c", entry[0], "-o", out], entry[1])
        name = os.path.basename(entry[0])
        return code, err, [(int(m[2]), m[3]) for m in ERROR.finditer(err) if os.path.basename(m[1]) == name]

    def symbols(self, path):
        """The kind of each symbol: U if it is only used, W for a definition that other files can have, else D."""
        found = {}
        for line in run([self.nm, "-P", path])[1].splitlines():
            name, kind = line.split()[:2]
            if kind.isupper() or kind in "wvu":
                # C1 and D1 may be the same function as C2 and D2, and have a definition or not.
                name = re.sub(r"(?<=[a-zA-Z0-9_])([CD])1(?=[EI])", r"\g<1>2", name)
                kind = "U" if kind in "Uwv" else "W" if kind in "WVu" else "D"
                found[name] = min(kind, found.get(name, kind))
        return found

    def demangle(self, names):
        out = run([self.cxxfilt, *names])[1].splitlines() if names else []
        return dict(zip(names, out))

    def names(self, theirs, own):
        """The most important difference between two sets of symbols."""
        only = [sorted(n for n in x.keys() - y.keys() if not EXPECTED.search(n)) for x, y in ((theirs, own), (own, theirs))]
        text = self.demangle(only[0] + only[1])
        # The name of a function without its arguments and those of its template.
        base = lambda n: re.sub(r"\(.*|<.*", "", text[n].replace("(anonymous namespace)", "{anonymous}")).split(" ")[-1]
        # An inherited constructor has the name of the base in it, which lamvil leaves out; it is never called from outside.
        inherited = {base(n) for n in only[0] if INHERITED.search(n)}
        only = [[n for n in names if base(n) not in inherited] for names in only]
        by_text, by_base = {text[n]: n for n in only[0]}, {base(n): n for n in reversed(only[0])}
        for table, key in (by_text, lambda n: text[n]), (by_base, base):
            for n in only[1]:
                if key(n) in table:
                    return "mangled" if table is by_text else "names", f"clang {table[key(n)]} lamvil {n}"
        weak = None
        for side, names, table in (("clang", only[0], theirs), ("lamvil", only[1], own)):
            for n in names:
                note = f"only {side} {'uses' if table[n] == 'U' else 'defines'} {text[n]}"
                if table[n] != "W":
                    return "names", note
                weak = weak or ("weak", note)
        return weak

    def reference(self, entry, flags, text, d):
        """What clang does with the file, and the exit code and output of the program, if it links."""
        key = hashlib.sha256("\0".join([self.version, str(self.a.run), entry[0], *flags, text]).encode()).hexdigest()
        found = self.cache.get(key)
        if not found:
            code, _, errors = self.compile(self.clang, entry, flags, d + "/clang.o")
            found = {"code": code, "errors": errors, "symbols": {} if code != 0 else self.symbols(d + "/clang.o")}
            if self.a.run and code == 0 and re.search(r"\bmain\b", text):
                if not run([*self.clang, d + "/clang.o", "-o", d + "/clang"])[0]:
                    found["output"] = run([d + "/clang"], timeout=10)[:2]
            # A timeout says nothing about the next time.
            if code is None or found.get("output", [0])[0] is None:
                return found
        self.used[key] = found
        return found

    def check(self, entry):
        text = open(entry[0], errors="replace").read()
        flags = entry[2] + self.flags
        with tempfile.TemporaryDirectory(dir=self.a.work) as d:
            clang = self.reference(entry, flags, text, d)
            code, theirs = clang["code"], clang["errors"]
            if code is None or code < 0 or (code and not theirs):
                return "skipped", ""
            own_code, err, own = self.compile(self.own, entry, flags, d + "/own.o")
            if own_code not in (0, 1):
                return "crash", (err.strip().splitlines() or [str(own_code)])[-1]
            if "not supported yet" in err:
                return "unsupported", re.search(r"(?:error: )?([^:\n]*?)(?: is| are)? not supported yet", err)[1]
            if own_code and not code:
                return "refused", f"{own[0][0]}: {own[0][1]}" if own else err.strip()[:200]
            if code and not own_code:
                return "accepted", f"{theirs[0][0]}: {theirs[0][1]}"
            if code:
                is_same = own and own[0][0] in {line for line, _ in theirs}
                return ("same", "") if is_same else ("lines", f"{own[0][0]}: {own[0][1]}" if own else err[:200])
            digest = hashlib.sha256(open(d + "/own.o", "rb").read()).hexdigest()
            if clang.get("own", [None])[0] != digest:
                verdict = self.outputs(d, text, clang["output"]) if "output" in clang else None
                clang["own"] = [digest, verdict or self.names(clang["symbols"], self.symbols(d + "/own.o")) or ("same", "")]
            return clang["own"][1]

    def outputs(self, d, text, expected):
        """What the program of lamvil does unlike that of clang, if that one succeeds."""
        if run([*self.clang, d + "/own.o", "-o", d + "/own"])[0]:
            return "output", "does not link"
        own = run([d + "/own"], timeout=10)[:2]
        if list(expected) != list(own) and expected[0] == 0 and not re.search(r"%p|%x|PRETTY", text):
            return "output", f"exit code {own[0]}"
        return None


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("corpus", nargs="+")
    parser.add_argument("--llvm", required=True, help="the directory with clang++")
    parser.add_argument("--cc", required=True)
    parser.add_argument("--run", action="store_true")
    parser.add_argument("--every", type=int, default=1)
    parser.add_argument("--filter", default="", help="a regular expression for the paths")
    parser.add_argument("--work", help="where temporary files go")
    parser.add_argument("--cache", help="a file for the results of clang, which only one process may use")
    parser.add_argument("-j", type=int, default=10)
    argv = os.sys.argv[1:]
    at = argv.index("--") if "--" in argv else len(argv)
    a = parser.parse_args(argv[:at])
    c = Comparison(a, argv[at + 1:])
    entries = sorted((e for e in entries_of(a.corpus) if re.search(a.filter, e[0])), key=lambda e: e[0])[::a.every]
    counts = collections.Counter()
    with concurrent.futures.ThreadPoolExecutor(a.j) as pool:
        for entry, (kind, note) in zip(entries, pool.map(c.check, entries)):
            counts[kind] += 1
            if kind not in ("same", "skipped"):
                print(kind, "/".join(entry[0].split("/")[-3:]), note[:400].replace("\n", " "), flush=True)
    if a.cache:
        with open(a.cache + ".new", "w") as f:
            json.dump(c.used, f)
        os.replace(a.cache + ".new", a.cache)
    print(", ".join(f"{n} {k}" for k, n in counts.most_common()))


if __name__ == "__main__":
    main()
