#!/usr/bin/env python3
"""verify.py SOURCE [FLAG]...: lamvil and clang report the errors that the comments expect

As with clang -verify: "expected-error {{part of the message}}", also @+1 or @-1 for another line, and a number or 1+
for how many. clang checks the comments, too.
"""
import collections
import re
import subprocess
import sys
from pathlib import Path

EXPECTED = re.compile(r"expected-error\s*(?:@([+-]\d+))?\s*(?:(\d+)(\+?))?\s*\{\{(.*?)\}\}")
ERROR = re.compile(r"^(\S+?):(\d+):\d+: (?:fatal )?error: (.*)", re.M)


def run(*command):
    r = subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=60)
    return r.returncode, r.stderr


path, flags = Path(sys.argv[1]), sys.argv[2:]
own_flags = {"-fnew-frontend"}
cxx = "" if path.suffix == ".c" else "++"
# The file and what it includes, by name.
texts = {p.name: p.read_text() for p in [path, *path.parent.glob("Inputs/*.h")]}
included = set(re.findall(r'#include "(?:Inputs/)?(\S+)"', texts[path.name])) | {path.name}
code, err = run("clang" + cxx, "-fsyntax-only", "-ferror-limit=0", "-Xclang", "-verify", "-Xclang",
                "-verify-ignore-unexpected=note,warning", *(f for f in flags if f not in own_flags), path)
wrong = [f"clang: {err}"] if code else []
code, err = run("lamvil" + cxx, "-fno-clang", "-ferror-limit=0", "-w", "-c", "-o", "/dev/null", *flags, path)
came = collections.defaultdict(list)
for file, line, message in ERROR.findall(err):
    came[Path(file).name, int(line)].append(message)
if code not in (0, 1) or bool(code) != bool(came):
    wrong.append(f"exit code {code}: {err[-2000:]}")
for name in included:
    for number, line in enumerate(texts[name].splitlines(), 1):
        for at, count, is_more, text in EXPECTED.findall(line):
            messages = came[name, number + int(at or 0)]
            found = [m for m in messages if text in m][: None if is_more else int(count or 1)]
            for m in found:
                messages.remove(m)
            if len(found) < int(count or 1):
                wrong.append(f"{name}:{number}: expected {text!r}, got {messages}")
wrong += [f"{name}:{line}: not expected: {m}" for (name, line), rest in came.items() for m in rest]
print("\n".join(wrong))
sys.exit(bool(wrong))
