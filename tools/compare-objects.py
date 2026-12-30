#!/usr/bin/env python3
"""Compare the objects of lamvil's object writer with those of LLVM's.

Both get the same code, so the bytes of each code section and the places that
relocations refer to must be the same. Data must be the same per symbol.
"""
import argparse
import concurrent.futures
import json
import os
import shlex
import struct
import subprocess
import sys
import tempfile

SHT_SYMTAB, SHT_RELA, SHT_NOBITS, SHT_GROUP = 2, 4, 8, 17
SHF_ALLOC, SHF_EXECINSTR, SHF_MERGE = 2, 4, 0x10
# Linker relaxation is allowed for the second one of each pair, calls are the same.
SAME_TYPE = {4: 2}  # R_X86_64_PLT32: R_X86_64_PC32


class Object:
    def __init__(self, path):
        d = self.data = open(path, 'rb').read()
        shoff, = struct.unpack_from('<Q', d, 0x28)
        num, names = struct.unpack_from('<HH', d, 0x3c)
        headers = [struct.unpack_from('<IIQQQQIIQQ', d, shoff + 64 * i) for i in range(max(num, 1))]
        if not num:
            headers = [struct.unpack_from('<IIQQQQIIQQ', d, shoff + 64 * i) for i in range(headers[0][5])]
        self.headers = headers
        self.sections = [self.string(headers[names], h[0]) for h in headers]
        self.symbols, self.relocs = [], {}
        long_sections = next((h for h in headers if h[1] == 18), None)
        for h in headers:
            if h[1] == SHT_SYMTAB:
                for i in range(h[5] // 24):
                    name, info, other, section, value, size = struct.unpack_from('<IBBHQQ', d, h[4] + 24 * i)
                    if section == 0xffff:
                        section, = struct.unpack_from('<I', d, long_sections[4] + 4 * i)
                    self.symbols.append((self.string(headers[h[6]], name), info, other & 3, section, value, size))
        for h in headers:
            if h[1] == SHT_RELA:
                self.relocs[h[7]] = [struct.unpack_from('<QQq', d, h[4] + 24 * i) for i in range(h[5] // 24)]
        self.definitions = {}
        for name, info, _, section, value, size in self.symbols:
            if name and 0 < section < 0xff00 and info & 15 not in (3, 4):
                self.definitions.setdefault((section, value), []).append(name)

    def string(self, table, offset):
        begin = table[4] + offset
        return self.data[begin:self.data.index(b'\0', begin)].decode()

    def content(self, n, begin=0, size=None):
        h = self.headers[n]
        size = h[5] - begin if size is None else size
        return bytes(size) if h[1] == SHT_NOBITS else self.data[h[4] + begin:h[4] + begin + size]

    def place(self, n, offset, bias, depth=0):
        """A description of an address in section n that does not depend on names of local symbols."""
        h = self.headers[n]
        if h[2] & SHF_EXECINSTR:
            return self.code_name(n), offset + bias
        if h[2] & SHF_MERGE and h[9] and h[2] & 0x20:
            data = self.content(n)
            begin = offset
            while begin >= h[9] and data[begin - h[9]:begin] != bytes(h[9]):
                begin -= h[9]
            end = offset
            while end < len(data) and data[end:end + h[9]] != bytes(h[9]):
                end += h[9]
            return data[begin:end], offset - begin + bias
        # The variable that contains the address, by content.
        best = None
        for (section, value), names in self.definitions.items():
            if section == n and value <= offset and (best is None or value > best[0]):
                best = value, names
        global_names = [x for x in best[1] if not x.startswith('.L')] if best else []
        if global_names:
            return min(global_names), offset - best[0] + bias
        if depth:
            return 'constant',
        relocs = {o - offset: self.target(x, 1) for o, *x in self.relocs.get(n, []) if offset <= o < offset + 8}
        return self.content(n, offset, 4), str(relocs), bias

    def code_name(self, n):
        first = min((v for v in self.definitions.items() if v[0][0] == n), default=None)
        return self.sections[n], min(first[1]) if first else ''

    def target(self, reloc, depth=0):
        info, addend = reloc
        name, sym_info, _, section, value, _ = self.symbols[info >> 32]
        kind = info & 0xffffffff
        kind = SAME_TYPE.get(kind, kind)
        if section == 0 or section >= 0xff00 or kind not in (1, 2):
            return kind, name, addend
        bias = -4 if kind == 2 else 0
        if sym_info >> 4 and sym_info & 15 != 3 and not self.is_code(section):
            return kind, (name, addend - bias + bias)
        return kind, self.place(section, value + addend - bias, bias, depth)

    def raw_target(self, reloc):
        info, addend = reloc
        name, _, _, section, value, _ = self.symbols[info >> 32]
        if 0 < section < 0xff00:
            return info & 0xffffffff, self.sections[section], value + addend, self.content(section)
        return info & 0xffffffff, name, addend

    def variables(self):
        """Variables with names that do not depend on the writer: flags, content and relocations."""
        out = {}
        for name, info, _, section, value, size in self.symbols:
            if name and not name.startswith('.L') and info & 15 in (1, 6) and 0 < section < 0xff00:
                relocs = {o - value: x for o, *x in self.relocs.get(section, []) if value <= o < value + size}
                h = self.headers[section]
                key = name, sum(x[0] == name for x in out)
                out[key] = (h[1], h[2] & ~0x200, self.content(section, value, size)), relocs
        return out

    def is_code(self, n):
        return self.headers[n][2] & SHF_EXECINSTR

    def code(self):
        out = {}
        for n, h in enumerate(self.headers):
            if h[2] & SHF_EXECINSTR and h[5]:
                out[self.code_name(n)] = n
        return out

    def global_symbols(self):
        """What the linker sees."""
        out = {}
        for name, info, other, section, value, size in self.symbols:
            if info >> 4:
                where = 'undefined' if not section else 'common' if section >= 0xff00 else self.sections[section]
                # Relocations may keep an unused name, or not.
                if where != 'undefined':
                    out[name] = info, other, where, size
        return out


def first_difference(a, b):
    return next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))


def compare(a, b):
    """Returns the differences as (kind, text)."""
    out = []
    x, y = a.code(), b.code()
    for name in sorted(set(x) ^ set(y)):
        out.append(('sections', f'{name} is only in {"lamvil" if name in x else "LLVM"}'))
    for name in set(x) & set(y):
        p, q = a.content(x[name]), b.content(y[name])
        ra = {o: r for o, *r in a.relocs.get(x[name], [])}
        rb = {o: r for o, *r in b.relocs.get(y[name], [])}
        if p != q:
            i = first_difference(p, q)
            out.append(('text', f'{name}: byte {i:#x} of {len(p):#x} and {len(q):#x}'))
        elif set(ra) != set(rb):
            out.append(('relocations', f'{name}: only one has {hex(min(set(ra) ^ set(rb)))}'))
        else:
            for o in ra:
                s, t = a.target(ra[o]), b.target(rb[o])
                if s != t and a.raw_target(ra[o]) != b.raw_target(rb[o]):
                    out.append(('relocations', f'{name}+{o:#x}: {s} {t}'))
                    break
        if a.headers[x[name]][8] != b.headers[y[name]][8]:
            out.append(('alignment', f'{name}: {a.headers[x[name]][8]} {b.headers[y[name]][8]}'))
    x, y = a.variables(), b.variables()
    for name in sorted(set(x) | set(y)):
        if name[0].startswith('DW.ref.'):
            continue
        if name not in x or name not in y or x[name][0] != y[name][0]:
            out.append(('variables', f'{name}: {x.get(name)} {y.get(name)}'))
            break
        ra, rb = x[name][1], y[name][1]
        if set(ra) != set(rb) or any(a.target(ra[o]) != b.target(rb[o]) for o in ra):
            out.append(('variables', f'{name}: relocations'))
            break
    x, y = a.global_symbols(), b.global_symbols()
    for name in sorted(set(x) | set(y)):
        if name.startswith('DW.ref.'):
            continue
        if x.get(name) != y.get(name):
            out.append(('symbols', f'{name}: {x.get(name)} {y.get(name)}'))
            break
    return out


def run(job):
    index, (directory, command, options) = job
    with tempfile.TemporaryDirectory(dir=options.work) as tmp:
        objects = []
        for route in ([], ['-codegen-limit=4294967295']):
            path = f'{tmp}/{len(objects)}.o'
            stats = f'{tmp}/stats{len(objects)}'
            # A compiler that hangs is a failure as well.
            r = subprocess.run(['timeout', '60'] + command + options.flags + route +
                               ['-stats', f'-report={stats}', '-c', '-o', path, '-w'],
                               cwd=directory, capture_output=True, text=True)
            if r.returncode:
                return index, [('compile', f'exit code {r.returncode} {r.stderr[-400:].strip()}')]
            lines = open(stats).read()
            if any(x in lines for x in ('\tobject: ', '\tfile: ')):
                reason = next(x for x in lines.splitlines() if '\tobject: ' in x or '\tfile: ' in x)
                return index, [('fallback', reason.split('\t')[2])]
            objects.append(Object(path))
        return index, compare(*objects)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--commands', required=True, help='compile_commands.json of a build of the test suite')
    p.add_argument('--cc', default='out/rel/bin/lamvil')
    p.add_argument('--work', default='/data/tmp/lamvil')
    p.add_argument('--filter', default='', help='only sources whose path contains this')
    p.add_argument('--every', type=int, default=1, help='only each N-th source')
    p.add_argument('--show', type=int, default=12)
    p.add_argument('-j', type=int, default=8)
    options, options.flags = p.parse_known_args()
    jobs = []
    for entry in json.load(open(options.commands)):
        if options.filter not in entry['file'] or not entry['file'].endswith(('.c', '.cpp', '.cc', '.cxx', '.C')):
            continue
        words = shlex.split(entry['command'])
        # The test suite runs the compiler under a timer.
        while not os.path.basename(words[0]).startswith(('clang', 'lamvil')):
            words = words[1:]
        # The compiler and the language come from here, the level from the command line.
        args, skip = [], False
        for w in words[1:]:
            if skip or w == '-c' or w.startswith('-O'):
                skip = False
            elif w in ('-o', '-MF', '-MT', '-MQ'):
                skip = True
            elif w not in ('-MD', '-MMD', '-stats', '-time') and not w.startswith('-report='):
                args.append(w)
        cc = os.path.abspath(options.cc) + ('' if entry['file'].endswith('.c') else '++')
        jobs.append((entry['directory'], [cc] + args, options))
    jobs = jobs[::options.every]
    kinds, same = {}, 0
    with concurrent.futures.ProcessPoolExecutor(options.j) as pool:
        for index, differences in pool.map(run, enumerate(jobs), chunksize=4):
            same += not differences
            for kind, text in differences:
                kinds.setdefault(kind, []).append(f'{jobs[index][1][-1]}: {text}')
    print(f'{len(jobs)} files, {same} the same')
    for kind, texts in sorted(kinds.items()):
        print(f'{kind}: {len(texts)}')
        for text in texts[:options.show]:
            print(f'  {text}')
    return any(k != 'fallback' for k in kinds)


if __name__ == '__main__':
    sys.exit(main())
