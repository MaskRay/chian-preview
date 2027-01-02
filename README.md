# lamvil

lamvil is a C and C++ compiler for x86-64 Linux and arm64 macOS with its own front end, optimizer and code generators.
It does not link LLVM. By default, files that it cannot compile go to clang, which also runs the linker. The ELF and
Mach-O object files that it writes link with those of GCC and Clang and use the system's C and C++ libraries.

> [!WARNING]
> **AI slop**: an LLM wrote most of this code, and no human has reviewed most of it. Do not rely on it.
>
> **Commit IDs are not stable**: history is rewritten and force-pushed without notice, and many commits are garbage. Do not
> link to a commit or base work on one.

## Status

lamvil is a research project. It compiles CTMark, SQLite, Lua, and hundreds of source files of LLVM.

- **Languages**: C99 to C23 and C++11 to C++26, including concepts, constant evaluation, exceptions and coroutines.
  C++20 modules, `_Float16` and `_BitInt` of more than 128 bits are not supported.
- **arm64 macOS**: `lamvil++ -fno-clang --target=arm64-apple-macosx15 -isysroot SDK -c a.cpp` on Linux writes a Mach-O
  file for Apple's linker and libc++. lamvil compiled this way also runs on macOS; its CMake build there is not tested.
  `-S` is not supported for this target.
- **Options** are those of Clang: `-O0`, `-O1`, `-O2`, `-g` (DWARF 5, or 4 with `-gdwarf-4`), `-fPIC`,
  `-march=x86-64-v3`, `-march=native`, and so on. For x86-64, `-S` writes Intel syntax.
- **Fallback**: a file that lamvil cannot compile goes to clang. `-fno-clang` makes that an error, and `-stats` reports
  it. Linking also goes through clang.

Compile time on one thread, against a release build of clang:

| File | clang `-O0` | lamvil `-O0` | clang `-O2` | lamvil `-O2` |
|---|---:|---:|---:|---:|
| sqlite3.c | 222 ms | 47 ms | 3174 ms | 388 ms |
| tramp3d-v4.cpp | 1673 ms | 304 ms | 10180 ms | 1050 ms |

On nine programs of CTMark, the output of `lamvil -O2` takes 4% more cycles than that of `clang -O2`, and is 2% larger.
On an Apple M4, 98 programs of the test suite's MultiSource/Benchmarks take 2% more cycles than with `clang -O2` (geometric
mean; 5% without fourinarow, which takes a tenth).

## Build

The build needs CMake, Ninja, a C++20 compiler, and a `clang` in `PATH`, which tells it where the system's headers are.

```sh
cmake -G Ninja -S . -B out/rel
ninja -C out/rel
```

`-DLAMVIL_CLANG=` selects another clang. If CMake finds LLVM (`-DLLVM_DIR=`), it also builds `lamvil-bridge`, which
turns LLVM bitcode into lamvil's IR for the tests and the fallback.

## Use

```sh
out/rel/bin/lamvil -O2 hello.c -o hello
out/rel/bin/lamvil++ -std=c++20 -O2 -c a.cpp
CC=$PWD/out/rel/bin/lamvil CXX=$PWD/out/rel/bin/lamvil++ cmake -G Ninja -S project -B build
```

Options that only lamvil has:

| Option | Meaning |
|---|---|
| `-fno-clang` | Do not use clang to compile |
| `-fskip-unused-declarations` | Do not look for errors in what nothing uses; saves up to 10% of the time at `-O0`. An initializer of a template's variable that only an unused function names is not run with it, and never is if the function is in a system header |
| `-fknown-headers=FILE` | Look for errors in what nothing uses in a header only once for all compilations that share FILE. Use one FILE for each program: programs that share one can lose the initializer of a template's variable that unused functions of a header reach |
| `-time`, `-stats` | Print the time of each phase, and what went to clang |
| `-emit-llvm` | Print the optimized IR as LLVM IR |
| `-verify` | Check the IR after each pass |
| `-bisect-limit=N`, `-print-bisect` | Stop after N passes, to find one that is wrong |

## Structure

```
source -> Lex -> Front -> HIR -> Lower -> IR -> Passes -> Target -> Object
```

| Directory | Contents |
|---|---|
| `lib/Lex` | Lexer, preprocessor |
| `lib/Front`, `lib/HIR` | Parser and semantic analysis; types, layouts, constant evaluation, names |
| `lib/Lower` | HIR to IR |
| `lib/IR`, `lib/Passes` | SSA IR and its optimizations |
| `lib/CodeGen`, `lib/Target` | Direct code generation for `-O0` and `-O1`; instruction selection for `-O2` |
| `lib/Machine` | Scheduling, register allocation and layout for `-O2` |
| `lib/Object` | Object files, unwind tables, debug information |
| `driver` | The commands `lamvil` and `lamvil++` |
| `bridge` | `lamvil-bridge`, the only part that uses LLVM |

There is no mutable global state, so compilations can run on several threads of one process.

## Test

The tests need `lit` and the tools of an LLVM build that has clang.

```sh
lit -sv --param build=$PWD/out/rel --param llvm=LLVM_BUILD/bin test
tools/testsuite.py --suite LLVM_TEST_SUITE --llvm LLVM_BUILD/bin --work DIR --dirs CTMark -O2
```

## Origin

- An LLM wrote most of the code, with very limited human steering.
- The optimization passes are cherry-picked from LLVM and work on a redesigned IR data model.
- The `-O0` code generator comes from
  [LLVM direct -O0 code generator](https://maskray.me/blog/llvm-direct-o0-code-generator).
- The `-O2` register allocator and scheduler were originally inspired by [lindwurm](https://github.com/MatzeB/lindwurm).
