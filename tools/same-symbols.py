#!/usr/bin/env python3
"""Compile sources of LLVM with two builds of lamvil and compare what each symbol defines.

  same-symbols.py OLD NEW --build DIR [--every N] [--from K] [--filter TEXT] [-j N] -- FLAGS...

The order of functions and the numbers of lambdas may differ: a relocation is the symbol, the
string or the contents that it refers to. Prints the symbols that only one object has and those
whose bytes differ. Numbers without a name are compared by 16 bytes, so a symbol that uses one can be
reported although only its neighbour in the section changed.
"""
import argparse
import bisect
import concurrent.futures
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile

ALLOC_STRINGS, EXECUTABLE = 0x20, 4


class Object:
    def __init__(self, path):
        d = self.data = open(path, "rb").read()
        read = lambda form, at: struct.unpack_from("<" + form, d, at)
        offset, = read("Q", 40)
        num, names = read("HH", 60)
        num = num or read("Q", offset + 32)[0]
        names = names if names != 0xffff else read("I", offset + 40)[0]
        self.sections = [read("IIQQQQIIQQ", offset + 64 * n) for n in range(num)]
        self.section_names = [self.text(self.sections[names][4] + s[0]) for s in self.sections]
        table = next(s for s in self.sections if s[1] == 2)
        strings = self.sections[table[6]][4]
        self.symbols = [read("IBBHQQ", table[4] + 24 * n) for n in range(table[5] // 24)]
        self.names = [re.sub(r"\d+\$_[0-9a-f]+", "N$_N", self.text(strings + s[0])) for s in self.symbols]
        self.relocations, self.functions = {}, {}
        for s in self.sections:
            if s[1] == 4:
                self.relocations.setdefault(s[7], []).extend(read("QQq", s[4] + 24 * n) for n in range(s[5] // 24))
        for r in self.relocations.values():
            r.sort()
        for s, name in zip(self.symbols, self.names):
            if self.isHere(s) and s[1] & 15 == 2:
                self.functions.setdefault(s[3], []).append((s[4], name))
        for f in self.functions.values():
            f.sort()

    def text(self, at):
        return self.data[at:self.data.index(b"\0", at)].decode(errors="replace")

    def isHere(self, symbol):
        return 0 < symbol[3] < 0xff00

    def bytesOf(self, section):
        s = self.sections[section]
        return b"" if s[1] == 8 else self.data[s[4]:s[4] + s[5]]

    def target(self, number, addend, kind, depth):
        s, name = self.symbols[number], self.names[number]
        if s[1] >> 4 or not self.isHere(s):
            return f"{name}+{addend}"
        section = s[3]
        flags = self.sections[section][2]
        # PC-relative ones count from the end of the field.
        at = s[4] + addend + (4 if kind in (2, 4) else 0)
        if flags & EXECUTABLE:
            functions = self.functions.get(section, [])
            i = bisect.bisect_right(functions, (at, "~")) - 1
            return f"{functions[i][1]}+{at - functions[i][0]}" if i >= 0 else f"{section}+{at}"
        if flags & ALLOC_STRINGS:
            d = self.bytesOf(section)
            return repr(d[at:d.find(b"\0", at)])
        if depth > 3:
            return self.section_names[section]
        # Without a symbol: an address, or a constant of at most 16 bytes.
        is_address = any(r[0] == at for r in self.relocations.get(section, ()))
        place = (s[4], s[5]) if s[5] else (at, 8 if is_address else 16)
        return f"{self.section_names[section]}:{self.contents(section, *place, depth + 1)}+{addend if s[5] else 0}"

    def contents(self, section, offset, size, depth=0):
        found = [(at - offset, info & 0xffffffff, self.target(info >> 32, addend, info & 0xffffffff, depth))
                 for at, info, addend in self.relocations.get(section, ()) if offset <= at < offset + size]
        data = self.bytesOf(section)[offset:offset + size]
        return hashlib.sha1(data + repr((found, size)).encode()).hexdigest()[:12]

    def definitions(self):
        found = {}
        for s, name in zip(self.symbols, self.names):
            is_local = not s[1] >> 4
            if not self.isHere(s) or s[1] & 15 not in (0, 1, 2, 6, 10) or not name or (is_local and name[:2] == ".L"):
                continue
            name = re.sub(r"\.\d+$", "", name) if is_local else name
            found.setdefault(name, []).append((s[1], s[5], self.contents(s[3], s[4], s[5])))
        return {name: sorted(d) for name, d in found.items()}


def compile_with(cc, entry, flags, path):
    args = re.findall(r"(?:-[DI]|-std=|-f(?:no-)?exceptions|-f(?:no-)?rtti)\S*", entry["command"].replace('\\"', '"'))
    try:
        r = subprocess.run([cc, "-fno-clang", *args, "-w", *flags, "-c", entry["file"], "-o", path], cwd=entry["directory"],
                           capture_output=True, timeout=120)
    except subprocess.TimeoutExpired:
        return "error: timeout"
    if r.returncode:
        return next((l for l in r.stderr.decode(errors="replace").splitlines() if "error" in l), f"error: exit code {r.returncode}")
    found = Object(path).definitions()
    os.unlink(path)
    return found


def test(a, flags, out, number, entry):
    old, new = (compile_with(cc, entry, flags, f"{out}/{number}.{i}.o") for i, cc in enumerate((a.old, a.new)))
    name = os.path.basename(entry["file"])
    if isinstance(old, str) or isinstance(new, str):
        return "" if isinstance(old, str) and isinstance(new, str) else f"{name}: {[x for x in (old, new) if isinstance(x, str)][0]}"
    gone, extra = sorted(old.keys() - new.keys()), sorted(new.keys() - old.keys())
    changed = [k for k in old if k in new and old[k] != new[k]]
    if not (gone or extra or changed):
        return ""
    return f"{name}: {len(gone)} gone {gone[:2]}, {len(extra)} new {extra[:2]}, {len(changed)} changed {changed[:2]}"


def main():
    argv = sys.argv[1:]
    flags = argv[argv.index("--") + 1:] if "--" in argv else ["-O0"]
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("old")
    ap.add_argument("new")
    ap.add_argument("--build", required=True, help="directory of LLVM with compile_commands.json")
    ap.add_argument("--every", type=int, default=20)
    ap.add_argument("--from", type=int, default=0, dest="first")
    ap.add_argument("--filter", default="")
    ap.add_argument("-j", type=int, default=10)
    a = ap.parse_args(argv[:argv.index("--")] if "--" in argv else argv)
    entries = [e for e in json.load(open(a.build + "/compile_commands.json"))
               if e["file"].endswith((".cpp", ".cc")) and a.filter in e["file"]][a.first::a.every]
    differ = 0
    with tempfile.TemporaryDirectory() as out, concurrent.futures.ThreadPoolExecutor(a.j) as pool:
        for line in pool.map(lambda x: test(a, flags, out, *x), enumerate(entries)):
            differ += bool(line)
            if line:
                print(line[:600], flush=True)
    print(f"{len(entries)} files, {differ} differ")


if __name__ == "__main__":
    main()
