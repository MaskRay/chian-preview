#!/usr/bin/env python3
"""Compare the output of lamvil -E with that of clang -E, but for white space.

With --objects, clang also compiles both, which must give the same objects: a
space that is missing between two tokens shows up there.
"""
import argparse
import concurrent.futures
import json
import os
import re
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--commands', help='a compile_commands.json')
parser.add_argument('--headers', nargs='*', default=[], help='C++ headers to include, each in a file of its own')
parser.add_argument('--lamvil', default='out/rel/bin/lamvil')
parser.add_argument('--clang', default='/data/tmp/lamvil/llvm/build/bin/clang')
parser.add_argument('--filter', default='', help='a part of the names of the files')
parser.add_argument('--every', type=int, default=1)
parser.add_argument('--objects', action='store_true')
parser.add_argument('-j', type=int, default=8)
args, flags = parser.parse_known_args()
args.lamvil = os.path.abspath(args.lamvil)

DROPPED = re.compile(r'^ *#(?: \d+ .*| *pragma.*)$', re.M)
SPACE = re.compile(r'\s+')
TIME = re.compile(r'"(?:[A-Z][a-z]{2} [ \d]\d \d{4}|\d\d:\d\d:\d\d)"')


def normalize(text):
    pragmas = [SPACE.sub('', l) for l in re.findall(r'^ *# *pragma.*$', text, re.M)]
    pragmas = [p for p in pragmas if not re.match(r'#pragma(once|push_macro|pop_macro|(GCC|clang)(system_header|diagnostic)|clang__set_pp_state)', p)]
    return TIME.sub('""', SPACE.sub('', DROPPED.sub('', text))), pragmas


def run(cmd, cwd):
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, timeout=120)
    return p.returncode, p.stdout.decode('latin-1'), p.stderr.decode('latin-1')


def difference(a, b):
    n = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
    return f'  clang: {a[max(0, n - 60):n + 80]!r}\n  lamvil: {b[max(0, n - 60):n + 80]!r}'


def compare(job):
    name, cwd, cmd, is_cxx = job
    suffix = '++' if is_cxx else ''
    code, expected, _ = run([args.clang + suffix, *cmd, '-E'], cwd)
    if code:
        return name, 'skipped', ''
    code, actual, errors = run([args.lamvil + suffix, *cmd, '-E', '-fno-clang'], cwd)
    if code:
        reason = re.search(r'error: (.*) is not supported yet', errors)
        return name, f'unsupported ({reason[1]})' if reason else 'error', errors[:400]
    x, y = normalize(expected), normalize(actual)
    if x != y:
        return name, 'differs', difference(x[0], y[0]) if x[0] != y[0] else difference(str(x[1]), str(y[1]))
    if args.objects:
        with tempfile.TemporaryDirectory() as tmp:
            source, out = os.path.join(tmp, 'a.ii' if is_cxx else 'a.i'), os.path.join(tmp, 'a.o')
            objects = []
            for text in (expected, actual):
                with open(source, 'w', encoding='latin-1') as f:
                    f.write(text)
                c = [a for a in cmd if a != name] + [source, '-w', '-O0', '-g0', '-c', '-o', out]
                code, _, errors = run([args.clang + suffix, *c], cwd)
                if code:
                    return name, 'object', errors[:400]
                with open(out, 'rb') as f:
                    objects.append(f.read())
            if objects[0] != objects[1]:
                return name, 'object', ''
    return name, 'same', ''


jobs = []
if args.commands:
    for entry in json.load(open(args.commands)):
        cmd = shlex.split(entry['command']) if 'command' in entry else entry['arguments']
        if args.filter not in entry['file']:
            continue
        # Without a wrapper that measures the time.
        while not re.search(r'(lamvil|clang|gcc|g|cc)(\+\+)?$', cmd[0]):
            cmd.pop(0)
        is_cxx = cmd[0].endswith('++')
        out = []
        skip = False
        for a in cmd[1:]:
            if skip or a in ('-c', '-MD', '-MMD'):
                skip = False
            elif a in ('-stats', '-time') or a.startswith('-report='):
                pass
            elif a in ('-o', '-MF', '-MT', '-MQ'):
                skip = True
            else:
                out.append(a)
        jobs.append((entry['file'], entry['directory'], out + flags, is_cxx))
jobs = jobs[::args.every]
with tempfile.TemporaryDirectory() as tmp:
    for i, header in enumerate(args.headers):
        path = os.path.join(tmp, f'{i}.cc')
        with open(path, 'w') as f:
            f.write(f'#include <{header}>\n')
        jobs.append((path, tmp, [path, *flags], True))
    names = dict(zip((j[0] for j in jobs[-len(args.headers):]), args.headers)) if args.headers else {}
    counts = {}
    with concurrent.futures.ThreadPoolExecutor(args.j) as pool:
        for name, kind, text in pool.map(compare, jobs):
            counts[kind] = counts.get(kind, 0) + 1
            if not kind.startswith(('same', 'skipped', 'unsupported')) and counts[kind] <= 60:
                print(f'{names.get(name, name)}: {kind}\n{text}')
print(', '.join(f'{n} {kind}' for kind, n in sorted(counts.items())))
raise SystemExit(any(kind in counts for kind in ('error', 'differs', 'object')))
