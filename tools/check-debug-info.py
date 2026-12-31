#!/usr/bin/env python3
"""Compares the variables that gdb, or on macOS lldb, shows with those of clang -O0.

check-debug-info.py [options] --compiler 'lamvil -fno-clang' FILE...

Each statement gets a marker in front of it, a call or a volatile store. The debugger stops at each marker and reads the
variables of all frames and of the file. Calls hide that stores to memory which others see are missing or come later.
With --kind store this shows, but variables of the file are left out: they have one place for the whole program. A
value that the tested program shows must be that of the reference; "not known" is counted, not an error, and so is
another value behind a reference: DWARF cannot say that a store to an object which is in memory is missing there. The
reference is built twice, with variables set to zeros and to a pattern: what differs is not initialized.
"""
import argparse, collections, concurrent.futures, itertools, json, os, shutil, subprocess, sys, tempfile

MARKER = "check_marker"
IS_MAC = sys.platform == "darwin"
OLD_C = ["-Wno-" + w for w in ("implicit-int", "implicit-function-declaration", "int-conversion",
                               "incompatible-pointer-types", "return-mismatch")]

# Runs in gdb.
GDB = r'''
import gdb, json, os
LIMIT = int(os.environ["CHECK_STOPS"])

def leaf(f):
    try:
        return f()
    except (gdb.error, RuntimeError, OverflowError, UnicodeDecodeError):
        return None

def show(v, depth=0):
    if v.is_optimized_out:
        return None
    t = v.type.strip_typedefs()
    c = t.code
    if c in (gdb.TYPE_CODE_INT, gdb.TYPE_CODE_CHAR, gdb.TYPE_CODE_BOOL, gdb.TYPE_CODE_ENUM):
        i = int(v)
        # An address, as the address space has it without randomization.
        return "pointer" if 0x555555554000 <= i < 0x800000000000 else str(i)
    if c in (gdb.TYPE_CODE_FLT, gdb.TYPE_CODE_COMPLEX):
        return v.format_string()
    if c in (gdb.TYPE_CODE_REF, gdb.TYPE_CODE_RVALUE_REF):
        return show(v.referenced_value(), depth + 1) if depth < 4 else "&"
    if c == gdb.TYPE_CODE_PTR:
        # Places differ between two programs, but not those that have names.
        address = int(v)
        if not address:
            return "0"
        s = gdb.execute("info symbol %d" % address, to_string=True)
        name = "" if s.startswith("No symbol") else s.split(" in section")[0]
        if "in section .text" in s and "+" in name:
            name = ""
        return name if name and not name.startswith((".", "_", "GCC_except")) else "pointer"
    if c in (gdb.TYPE_CODE_STRUCT, gdb.TYPE_CODE_UNION) and depth < 4:
        r = {}
        for f in t.fields():
            if hasattr(f, "bitpos") and not f.artificial:
                r[f.name or "#%d" % len(r)] = leaf(lambda: show(v[f], depth + 1))
        return r
    if c == gdb.TYPE_CODE_ARRAY and depth < 4:
        low, high = t.range()
        return [leaf(lambda: show(v[i], depth + 1)) for i in range(low, min(high + 1, low + 8))]
    return "?"

def variables(frame):
    r = []
    seen = {}
    line = frame.find_sal().line
    try:
        block = frame.block()
    except RuntimeError:
        return r
    while block and not block.is_global and not block.is_static:
        for s in block:
            if (s.is_variable or s.is_argument) and s.name:
                # Compilers differ in the scopes: clang has none for a handler.
                is_ref = s.type.strip_typedefs().code in (gdb.TYPE_CODE_REF, gdb.TYPE_CODE_RVALUE_REF)
                name = "&" * is_ref + s.name
                # Of a member of a class template, clang names the line in the class.
                if not s.is_argument:
                    name += ":%d" % s.line
                n = seen[name] = seen.get(name, 0) + 1
                # What is declared below, or initialized now, has no value yet.
                if s.is_argument or s.line < line:
                    r.append(["%s/%d" % (name, n), leaf(lambda: show(s.value(frame)))])
        if block.function:
            break
        block = block.superblock
    return r

# Those of the file of `frame`.
def global_variables(frame):
    try:
        block = frame.block()
    except RuntimeError:
        return []
    names = {}
    for b in (block.static_block, block.global_block):
        for s in b or ():
            if s.is_variable and s.name and not s.name.startswith("check_marker"):
                names.setdefault(s.name, s)
    return [[n, leaf(lambda: show(names[n].value(frame)))] for n in sorted(names)[:200]]

def frames(f):
    newest = f
    r = []
    while f and f.is_valid() and f.name() and len(r) < 6:
        r.append([f.name().split("(")[0], variables(f)])
        if f.name() == "main":
            break
        f = f.older()
    if r:
        r.append(["globals", global_variables(newest)])
    return r

out = open(os.environ["CHECK_OUTPUT"], "w")
is_call = os.environ["CHECK_KIND"] == "call"
gdb.execute("set pagination off")
gdb.execute("set width 0")
gdb.execute("set print object off")
gdb.execute("handle SIGALRM nostop noprint pass", to_string=True)
if is_call:
    gdb.execute("break check_marker", to_string=True)
else:
    gdb.execute("break main", to_string=True)
gdb.execute("run > /dev/null 2>&1 < /dev/null", to_string=True)
if not is_call:
    gdb.execute("delete", to_string=True)
    gdb.execute("watch -location check_marker_value", to_string=True)
    gdb.execute("continue", to_string=True)
for stop in range(LIMIT if is_call else 2 * LIMIT):
    if not gdb.selected_inferior().pid:
        break
    number = int(gdb.parse_and_eval("number" if is_call else "check_marker_value"))
    if number == -1:
        gdb.execute("continue", to_string=True)
        continue
    f = gdb.newest_frame()
    out.write(json.dumps([number, frames(f.older() if is_call else f)]) + "\n")
    gdb.execute("continue", to_string=True)
out.close()
if gdb.selected_inferior().pid:
    gdb.execute("kill", to_string=True)
'''

# Runs in lldb: the same.
LLDB = r'''
import json, os, lldb
LIMIT = int(os.environ["CHECK_STOPS"])
FLOATS = {getattr(lldb, "eBasicType" + n) for n in ("Half", "Float", "Double", "LongDouble", "FloatComplex",
                                                    "DoubleComplex", "LongDoubleComplex")}

# GetValueAsSigned() returns all 64 bits of a register, also for smaller types.
def number_of(v, is_signed):
    error = lldb.SBError()
    data = v.GetData()
    if not data.GetByteSize():
        return None
    raw = data.ReadRawData(error, 0, data.GetByteSize())
    return None if error.Fail() else int.from_bytes(raw, "little", signed=is_signed)

def show(v, depth=0):
    if not v.IsValid() or v.GetError().Fail():
        return None
    v = v.GetNonSyntheticValue()
    t = v.GetType().GetCanonicalType()
    c = t.GetTypeClass()
    if c == lldb.eTypeClassReference:
        return show(v.Dereference(), depth + 1) if depth < 4 else "&"
    if c == lldb.eTypeClassPointer:
        address = number_of(v, False)
        if address is None:
            return None
        if not address:
            return "0"
        place = v.GetTarget().ResolveLoadAddress(address)
        symbol = place.GetSymbol()
        offset = address - symbol.GetStartAddress().GetLoadAddress(v.GetTarget()) if symbol.IsValid() else 0
        name = symbol.GetName() if symbol.IsValid() else ""
        if offset and symbol.GetType() != lldb.eSymbolTypeData:
            name = ""
        return "%s + %d" % (name, offset) if name and not name.startswith((".", "_", "l_", "GCC_except")) else "pointer"
    if c in (lldb.eTypeClassStruct, lldb.eTypeClassClass, lldb.eTypeClassUnion) and depth < 4:
        r = {}
        for i in range(v.GetNumChildren()):
            x = v.GetChildAtIndex(i, lldb.eNoDynamicValues, False)
            if not (x.GetName() or "").startswith("_vptr"):
                r[x.GetName() or "#%d" % len(r)] = show(x, depth + 1)
        return r
    if c == lldb.eTypeClassArray and depth < 4:
        return [show(v.GetChildAtIndex(i), depth + 1) for i in range(min(v.GetNumChildren(), 8))]
    if t.GetBasicType() in FLOATS:
        return v.GetValue()
    if c in (lldb.eTypeClassBuiltin, lldb.eTypeClassEnumeration):
        i = number_of(v, True)
        if i is None:
            return None
        # An address, as the address space has it without randomization.
        return "pointer" if 0x100000000 <= i < 0x800000000000 else str(i)
    return "?"

def variables(frame):
    r, file = [], {}
    seen = {}
    line = frame.GetLineEntry().GetLine()
    for v in frame.GetVariables(True, True, True, True, lldb.eNoDynamicValues):
        name = v.GetName()
        if not name or name.startswith("check_marker"):
            continue
        if v.GetValueType() in (lldb.eValueTypeVariableGlobal, lldb.eValueTypeVariableStatic):
            file.setdefault(name, v)
            continue
        is_argument = v.GetValueType() == lldb.eValueTypeVariableArgument
        declared = v.GetDeclaration().GetLine()
        name = "&" * (v.GetType().GetCanonicalType().GetTypeClass() == lldb.eTypeClassReference) + name
        if not is_argument:
            name += ":%d" % declared
        n = seen[name] = seen.get(name, 0) + 1
        if is_argument or declared < line:
            r.append(["%s/%d" % (name, n), show(v)])
    return r, file

def frames(thread, first):
    r = []
    file = {}
    for f in list(thread)[first:first + 6]:
        name = (f.GetFunctionName() or "").split("(")[0]
        if not name:
            break
        values, statics = variables(f)
        r.append([name, values])
        file = file or statics
        if name == "main":
            break
    if r:
        r.append(["globals", [[n, show(file[n])] for n in sorted(file)[:200]]])
    return r

def check(debugger):
    debugger.SetAsync(False)
    target = debugger.GetSelectedTarget()
    is_call = os.environ["CHECK_KIND"] == "call"
    target.BreakpointCreateByName("check_marker" if is_call else "main")
    info = lldb.SBLaunchInfo([])
    info.AddOpenFileAction(0, "/dev/null", True, False)
    info.AddOpenFileAction(1, "/dev/null", False, True)
    info.AddOpenFileAction(2, "/dev/null", False, True)
    process = target.Launch(info, lldb.SBError())
    marker = target.FindFirstGlobalVariable("check_marker_value")
    if not is_call:
        target.DeleteAllBreakpoints()
        target.WatchAddress(marker.GetLoadAddress(), 4, False, True, lldb.SBError())
        process.Continue()
    with open(os.environ["CHECK_OUTPUT"], "w") as out:
        for stop in range(LIMIT if is_call else 2 * LIMIT):
            if process.GetState() != lldb.eStateStopped:
                break
            thread = process.GetSelectedThread()
            if thread.GetStopReason() not in (lldb.eStopReasonBreakpoint, lldb.eStopReasonWatchpoint):
                break
            value = thread.GetFrameAtIndex(0).FindVariable("number") if is_call else marker
            number = value.GetValueAsSigned()
            if number != -1:
                out.write(json.dumps([number, frames(thread, is_call)]) + "\n")
            process.Continue()
    process.Kill()

def __lldb_init_module(debugger, names):
    check(debugger)
'''


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, errors="replace", **kw)


def places(node, out):
    """Offsets of the statements that get a marker."""
    if not isinstance(node, dict):
        return
    kind = node.get("kind", "")
    # The statements of functions that the compiler defines are at the name of the class.
    if any(node.get(k) for k in ("constexpr", "consteval", "isImplicit", "explicitlyDefaulted")):
        return
    if kind == "CompoundStmt":
        for child in node.get("inner", []):
            begin = child.get("range", {}).get("begin", {})
            if child.get("kind") not in ("CaseStmt", "DefaultStmt", "NullStmt", "AttributedStmt") and "offset" in begin:
                out.add(begin["offset"])
    for child in node.get("inner", []):
        places(child, out)


def instrument(args, path, work, is_cxx):
    clang = args.clang + ("++" if is_cxx else "")
    std = ["-std=" + args.std_cxx] if is_cxx else ["-std=" + args.std, *OLD_C]
    # The headers of macOS have blocks, which only clang knows.
    text = run([clang, *std, "-w", "-E", "-P", "-fno-blocks", "-I", os.path.dirname(path), path])
    if text.returncode:
        return None
    source = os.path.join(work, "t.cpp" if is_cxx else "t.c")
    open(source, "w").write(text.stdout)
    ast = run([clang, *std, "-w", "-fsyntax-only", "-Xclang", "-ast-dump=json", source])
    if ast.returncode or len(ast.stdout) > 200 << 20:
        return None
    offsets = set()
    sys.setrecursionlimit(20000)
    places(json.loads(ast.stdout), offsets)
    data = text.stdout.encode()
    declaration = 'extern "C" void %s(int);' % MARKER if is_cxx else "void %s(int);" % MARKER
    if args.kind != "call":
        declaration = "extern %svolatile int check_marker_value;" % ('"C" ' if is_cxx else "")
    parts, last = [(declaration + "\n").encode()], 0
    for number, offset in enumerate(sorted(offsets), 1):
        # A watchpoint stops behind a store. The second one keeps that place apart from the one behind the statement if
        # this has no instructions.
        text = "\n%s(%d);\n" % (MARKER, number)
        if args.kind == "store":
            text = "\ncheck_marker_value = %d; check_marker_value = -1;\n" % number
        parts += [data[last:offset], text.encode()]
        last = offset
    parts.append(data[last:])
    open(source, "wb").write(b"".join(parts))
    return source


def record(args, work, name, compiler, source, is_cxx):
    """The stops of the program that `compiler` makes, or None."""
    exe = os.path.join(work, name)
    compiler = compiler.split()
    if is_cxx:
        compiler[0] += "++"
    std = ["-std=" + args.std_cxx] if is_cxx else ["-std=" + args.std, *OLD_C]
    r = run([*compiler, *std, "-w", "-g", source, os.path.join(args.work, "marker.o"), "-lm", "-o", exe], timeout=60)
    if r.returncode:
        return None
    env = dict(os.environ, CHECK_OUTPUT=exe + ".out", CHECK_STOPS=str(args.stops), CHECK_KIND=args.kind)
    debugger = ["gdb", "-nx", "-batch", "-iex", "set debuginfod enabled off", "-iex", "set auto-load off", "-x",
                args.script, exe]
    if IS_MAC:
        debugger = ["lldb", "-x", "-b", "-o", "command script import " + args.script, exe]
    try:
        r = run(debugger, env=env, cwd=work, timeout=args.timeout)
    except subprocess.TimeoutExpired:
        pass
    if not os.path.exists(exe + ".out"):
        return None
    stops = []
    for line in open(exe + ".out"):
        try:
            stops.append(json.loads(line))
        except json.JSONDecodeError:
            break
    return stops


class Result:
    def __init__(self):
        self.counts = collections.Counter()
        self.wrong = []
        self.missing = set()


def compare(zero, pattern, value, where, result, is_part=False):
    if isinstance(zero, dict) and isinstance(pattern, dict) and isinstance(value, dict):
        for k in zero:
            compare(zero[k], pattern.get(k), value.get(k), where + "." + k, result, True)
    elif isinstance(zero, list) and isinstance(pattern, list) and isinstance(value, list):
        for i, (a, b, c) in enumerate(zip(zero, pattern, value)):
            compare(a, b, c, "%s[%d]" % (where, i), result, True)
    elif zero != pattern or zero is None:
        result.counts["unset"] += 1
    elif value is None:
        result.counts["unknown"] += 1
    elif zero == value:
        result.counts["right"] += 1
    elif ": &" in where:
        result.counts["old behind a reference"] += 1
    elif IS_MAC and is_part and value in ("0", "0.0"):
        # What is not known of an object is 0 in lldb, also in programs of clang.
        result.counts["0 in an object"] += 1
    else:
        result.counts["wrong"] += 1
        result.wrong.append((where, zero, value))


def pair_frames(stops):
    """The frames that belong together: tail recursion that became a loop leaves fewer frames of a function."""
    runs = [[list(g) for _, g in itertools.groupby(s[:-1], key=lambda f: f[0])] for s in stops]
    for same in zip(*runs):
        if len({g[0][0] for g in same}) != 1:
            break
        # Older frames than the script reads may be missing.
        is_whole = len({len(g) for g in same}) == 1 and all(len(g) == 1 or g is not r[-1] for g, r in zip(same, runs))
        yield from zip(*(g if is_whole else g[:1] for g in same))
    yield [s[-1] for s in stops]


def check(args, path):
    result = Result()
    is_cxx = not path.endswith(".c")
    work = tempfile.mkdtemp(dir=args.work)
    try:
        source = instrument(args, path, work, is_cxx)
        reference = args.clang + " -O0 -fno-math-errno -ffp-contract=off -ftrivial-auto-var-init="
        compilers = {"zero": reference + "zero", "pattern": reference + "pattern", "tested": args.compiler}
        runs = []
        for name, compiler in compilers.items():
            runs.append(source and record(args, work, name, compiler, source, is_cxx))
            if not runs[-1]:
                result.counts["skipped: " + (name if source else "instrument")] += 1
                return path, result
        # The reference calls functions of the library that the compiler may inline.
        reached = {s[0] for s in runs[0]}
        runs[2] = [s for s in runs[2] if s[0] in reached]
        for i, (zero, pattern, tested) in enumerate(zip(*runs)):
            if not zero[0] == pattern[0] == tested[0]:
                # The way of the program depends on a variable that is not initialized, or a marker was removed.
                result.counts["diverged"] += 1
                break
            result.counts["stops"] += 1
            for a, b, c in pair_frames([zero[1], pattern[1], tested[1]]):
                if a[0] == "globals" and args.kind == "store":
                    continue
                b, c = dict(b[1]), dict(c[1])
                for name, value in a[1]:
                    if name not in c:
                        result.counts["missing"] += 1
                        result.missing.add("%s: %s" % (a[0], name))
                    else:
                        where = "stop %d, marker %d, %s: %s" % (i, zero[0], a[0], name)
                        compare(value, b.get(name), c[name], where, result)
    except subprocess.TimeoutExpired:
        result.counts["skipped: timeout"] += 1
    finally:
        if args.keep:
            print("in", work)
        else:
            shutil.rmtree(work)
    return path, result


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--compiler", required=True, help="with options; ++ is added to its name for C++")
    p.add_argument("--clang", default="clang")
    p.add_argument("--kind", choices=("call", "store"), default="call")
    p.add_argument("--stops", type=int, default=150)
    p.add_argument("--timeout", type=int, default=20)
    p.add_argument("--jobs", type=int, default=12)
    p.add_argument("--std", default="gnu11")
    p.add_argument("--std-cxx", default="c++17")
    p.add_argument("--show", type=int, default=2, help="wrong values to print for each file")
    p.add_argument("--missing", action="store_true", help="print the variables that only the reference has")
    p.add_argument("--keep", action="store_true", help="keep the programs")
    p.add_argument("files", nargs="+")
    args = p.parse_args()
    # The python3 of macOS sets it, and lamvil does not support it.
    os.environ.pop("CPATH", None)
    args.work = tempfile.mkdtemp(prefix="check-debug-info.")
    args.script = os.path.join(args.work, "script.py")
    open(args.script, "w").write(LLDB if IS_MAC else GDB)
    marker = os.path.join(args.work, "marker.c")
    open(marker, "w").write("volatile int check_marker_value;\nvoid check_marker(int number) {}\n")
    run([args.clang, "-g", "-c", marker, "-o", os.path.join(args.work, "marker.o")])
    total = collections.Counter()
    num_wrong = 0
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for path, r in pool.map(lambda f: check(args, os.path.abspath(f)), args.files):
            total += r.counts
            if r.wrong:
                num_wrong += 1
                print("%s: %d wrong" % (path, len(r.wrong)))
                for where, expected, value in r.wrong[: args.show]:
                    print("  %s is %s, not %s" % (where, expected, value))
            if r.missing and args.missing:
                print("%s: no entry for %s" % (path, ", ".join(sorted(r.missing))))
    if not args.keep:
        shutil.rmtree(args.work)
    counts = ", ".join("%s %d" % x for x in sorted(total.items()))
    print("%d files, %d with wrong values; %s" % (len(args.files), num_wrong, counts))
    return bool(num_wrong)


if __name__ == "__main__":
    sys.exit(main())
