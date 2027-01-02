// Compile, link and run at each level, in one command and in two.
// RUN: rm -rf %t && mkdir %t && cd %t && cp %s a.c && echo 'int sub(int x) { return x - 1; }' > b.c
// RUN: lamvil -O0 -verify a.c b.c -o a0 && ./a0 | FileCheck %s
// RUN: lamvil -O1 -verify a.c -x c b.c -o a1 && ./a1 | FileCheck %s
// RUN: lamvil -Werror -c b.c && lamvil -O2 -verify a.c b.o -o a2 && ./a2 | FileCheck %s
// CHECK: 41 7

// The file or -x decides the language, lamvil++ only links libstdc++.
// RUN: echo 'int class; int f(int x) { return x; }' > c.c && echo 'extern "C" int f(int); int main() { delete new int; return f(0); }' > d.cc
// RUN: lamvil++ -fno-clang c.c d.cc -o cxx && ./cxx
// RUN: lamvil++ -fclang c.c d.cc -o cxx && ./cxx
// RUN: lamvil++ -S c.c -o /dev/null && lamvil++ -fsyntax-only -fclang c.c
// RUN: not lamvil++ -fno-clang -x c++ -c c.c 2>&1 | FileCheck %s --check-prefix=CXX
// CXX: c.c:1:[[#]]: error:
// -x is for the inputs behind it.
// RUN: lamvil++ -fno-clang c.c -x c++ d.cc -x none -o cxx && ./cxx && lamvil++ -fno-clang -ftemplate-depth=512 -x c c.c -xnone d.cc -o cxx && ./cxx
// RUN: echo 'bool b = true;' > e.c && lamvil -fno-clang -fsyntax-only -x c++ e.c -x none

// clang, which explains errors, reads standard input again.
// RUN: echo 'int f = x;' | not lamvil -x c -c - -o in.o 2>&1 | FileCheck %s --check-prefix=INPUT
// RUN: not lamvil -x c -fsyntax-only - < d.cc 2>&1 | FileCheck %s --check-prefix=INPUT
// INPUT: <stdin>:1:{{.*}} error:
// RUN: echo 'int g = __LINE__;' | lamvil -E -x c - | FileCheck %s --check-prefix=PIPE
// PIPE: int g = 1;

// The dependency file names the output of the user.
// RUN: lamvil -c -MD a.c -o x.o && FileCheck %s --check-prefix=DEP < x.d
// DEP: x.o: a.c
// Also if the object is only a step to the program, and for -E.
// RUN: lamvil -fno-clang -MMD a.c b.o -o prog && FileCheck %s --check-prefix=PROG < prog.d
// RUN: rm prog.d && lamvil -fclang -MMD a.c b.o -o prog && FileCheck %s --check-prefix=PROG < prog.d
// PROG: prog: a.c
// RUN: cp b.c 'b#.c' && lamvil -fno-clang -E -MMD 'b#.c' > /dev/null && FileCheck %s --check-prefix=HASH < 'b#.d'
// HASH: b\#.o: b\#.c
// RUN: lamvil -c -MJ y.json b.c && FileCheck %s --check-prefix=JSON < y.json
// JSON: "file": "b.c"
// RUN: cp b.c ./-b.c && lamvil -fno-clang -c -o x.o -- -b.c
// Kbuild and distributions pass options of the preprocessor so.
// RUN: lamvil -fno-clang -c -Wp,-MMD,y.d a.c -o x.o && FileCheck %s --check-prefix=DEP < y.d
// RUN: lamvil -fno-clang -E -Wp,-Dsub=macro,-Dx=y b.c | FileCheck %s --check-prefix=MACROS
// MACROS: int macro(int y)
// RUN: not lamvil -c b.c -o 2>&1 | FileCheck %s --check-prefix=NO-VALUE
// NO-VALUE: argument to '-o' is missing

// -### prints the commands and runs none: lamvil compiles in its own process, and clang says how it links.
// RUN: lamvil -fno-clang -### '-DX="$"' a.c b.c -lm -o no 2>&1 | FileCheck %s --check-prefix=COMMANDS && not ls no
// COMMANDS:      {{^}} (in-process){{$}}
// COMMANDS-NEXT: {{^}} "{{.*}}lamvil" "-fno-clang" "-DX=\"\$\"" "a.c" "-lm" "-c" "-o" "[[A:.*]]"{{$}}
// COMMANDS-NEXT: {{^}} (in-process){{$}}
// COMMANDS-NEXT: "b.c" "-lm" "-c" "-o" "[[B:.*]]"{{$}}
// COMMANDS-NOT:  search starts here
// COMMANDS:      {{ld|lld}}{{.*}}" {{.*}}"-o" "no" {{.*}}"[[A]]" "[[B]]" "-lm"
// RUN: lamvil -fno-clang -### -E a.c 2>&1 | count 2 && lamvil -### -fclang -c a.c -o no.o 2>&1 | grep '"-cc1"' && not ls no.o
// -v also runs them, and prints where headers are searched in the form that CMake reads.
// RUN: mkdir inc && lamvil -fno-clang -v -iquote . -I inc -I none -E b.c 2>&1 >/dev/null | FileCheck %s --check-prefix=SEARCH
// SEARCH:      "-E" "b.c"{{$}}
// SEARCH-NEXT: {{^}}#include "..." search starts here:{{$}}
// SEARCH-NEXT: {{^}} .{{$}}
// SEARCH-NEXT: {{^}}#include <...> search starts here:{{$}}
// SEARCH-NEXT: {{^}} inc{{$}}
// SEARCH-NOT:  none
// SEARCH:      {{^}} /usr/include{{$}}
// SEARCH-NEXT: {{^}}End of search list.{{$}}
// RUN: lamvil -fno-clang -v -c b.c -o v.o 2>&1 | grep 'End of search list' && ls v.o

// lamvil itself says that a source is missing, also if clang would compile it.
// RUN: not lamvil b.c missing.c -o x 2>&1 | FileCheck %s --check-prefix=MISSING --implicit-check-not=error
// RUN: not lamvil -S missing.c 2>&1 | FileCheck %s --check-prefix=MISSING --implicit-check-not=error
// MISSING: lamvil: error: missing.c: No such file or directory

// RUN: printf '#warning  hey 1\nchar t[] = __DATE__ __TIME__;\n' > w.c
// RUN: env SOURCE_DATE_EPOCH=86400 lamvil -fno-clang -E w.c 2>&1 | FileCheck %s --check-prefixes=EPOCH,WARNING
// EPOCH-DAG: "Jan  2 1970" "00:00:00"
// WARNING-DAG: w.c:1:1: warning: hey 1 [-W#warnings]
// RUN: lamvil -fno-clang -Werror -Wno-error=cpp -c w.c 2>&1 | FileCheck %s --check-prefix=WARNING
// RUN: not lamvil -fno-clang -Werror -c w.c 2>&1 | FileCheck %s --check-prefix=WERROR
// WERROR: w.c:1:1: error: hey 1 [-Werror,-W#warnings]
// RUN: lamvil -fno-clang -Werror -Wno-cpp -c w.c 2>&1 | count 0 && lamvil -fno-clang -w -Wall -c w.c 2>&1 | count 0
// One warning or a group as an error, which -Wno-error alone does not undo.
// RUN: printf 'int r(void) {}\nint u(void) { int x; return x; }\n' > r.c
// RUN: not lamvil -fno-clang -Wno-return-type -Werror=return-type -Wno-error -c r.c 2>&1 | FileCheck %s --check-prefix=ONE
// ONE:     r.c:1:14: error: {{.*}} [-Werror,-Wreturn-type]
// ONE-NOT: uninitialized
// RUN: not lamvil -fno-clang -Werror=all -Wno-error=return-type -c r.c 2>&1 | FileCheck %s --check-prefix=GROUP
// GROUP:     r.c:1:14: warning: {{.*}} [-Wreturn-type]
// GROUP:     r.c:2:29: error: {{.*}} [-Werror,-Wuninitialized]
// -MMD counts in front of -MD, too.
// RUN: printf '#include <stddef.h>\n' > h.c && lamvil -fno-clang -MMD -MD -c h.c && not grep stddef h.d

// RUN: lamvil -O2 -bisect-limit=1 -print-bisect -c a.c 2>&1 | FileCheck %s --check-prefix=BISECT
// BISECT:     bisect 1: lower-expect on get
// BISECT-NOT: bisect

// Options of the linker do not matter to the front end.
// RUN: lamvil -fno-clang -c a.c --ld-path=ld -fuse-ld=lld -B . -T x.ld -Xlinker -S -z now -u main -e main -rpath . \
// RUN:   -rtlib=libgcc --rtlib=libgcc -unwindlib=libgcc --unwindlib=libgcc -stdlib=libstdc++ -r -s -static -shared \
// RUN:   -rdynamic -pie -no-pie -nopie -static-pie -static-libgcc -shared-libgcc -static-libstdc++ -nostdlib \
// RUN:   -nostdlib++ -nodefaultlibs -nostartfiles -nolibc -fuse-linker-plugin -fno-use-linker-plugin -L . -l m \
// RUN:   -framework Foo.c
// RUN: not lamvil -fno-clang -c a.c -stdlib=libc++ 2>&1 | FileCheck %s --check-prefix=LIBCXX
// LIBCXX: lamvil: error: a.c: -stdlib is not supported yet
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -stdlib=libc++ -c a.c
// What turns sanitizers off asks for nothing.
// RUN: lamvil -fno-clang -c a.c -fno-sanitize=all -fno-sanitize-recover=all -fno-sanitize-trap -fno-diagnostics-color
// Limits on what diagnostics show.
// RUN: lamvil -fno-clang -c a.c -ftemplate-backtrace-limit=0 -fmacro-backtrace-limit=0 -fconstexpr-backtrace-limit=0 \
// RUN:   -fcaret-diagnostics-max-lines=1 -fspell-checking-limit=0 -fno-elide-type
// Objects from C ask for no executable stack as it is.
// RUN: lamvil -fno-clang -c a.c -Wa,--noexecstack

// -fsyntax-only writes no object.
// RUN: rm -f a.o && lamvil -fno-clang -fsyntax-only a.c && not ls a.o
// RUN: not lamvil -fno-clang -fsyntax-only -Dsub=1 a.c 2>&1 | FileCheck %s --check-prefix=SYNTAX
// SYNTAX: a.c:[[#]]:[[#]]: error: expected
// RUN: not lamvil -fno-clang -fsyntax-only a.c b.c 2>&1 | FileCheck %s --check-prefix=SEVERAL
// SEVERAL: lamvil: error: -fsyntax-only with several files or -MD is not supported yet

// Nothing here falls back to LLVM or clang. clang does all that has LLVM options.
// RUN: lamvil -O0 -stats -time -c a.c 2>&1 | FileCheck %s --check-prefix=DIRECT
// RUN: lamvil -O2 -stats -time -c a.c 2>&1 | FileCheck %s --check-prefix=DIRECT
// RUN: lamvil -O0 -fclang -stats -time -c a.c 2>&1 | FileCheck %s --check-prefixes=REPORT,BRIDGE
// RUN: lamvil -O2 -codegen-limit=9 -stats -time -report=report -c a.c && FileCheck %s --check-prefixes=REPORT,LLVM < report
// RUN: lamvil -fno-clang -c -S -MD a.c b.c && FileCheck %s --check-prefix=ASM < a.s && ls b.s && FileCheck %s --check-prefix=DEP-S < a.d
// clang has the syntax of AT&T, and lamvil writes no assembly for macOS.
// RUN: lamvil -stats -S -masm=att a.c -o - 2>&1 | FileCheck %s --check-prefix=ATT
// RUN: not lamvil -fno-clang -S --target=arm64-apple-macos b.c 2>&1 | FileCheck %s --check-prefix=MACOS
// RUN: lamvil -O2 -S -emit-llvm a.c -o - | FileCheck %s --check-prefix=IR
// RUN: lamvil -O2 -fclang -S -emit-llvm a.c -o - | FileCheck %s --check-prefix=IR
// DIRECT:      a.c	time	preprocessor	{{[0-9.]+$}}
// DIRECT-NEXT: a.c	time	parser and lowering	{{[0-9.]+$}}
// DIRECT-NEXT: a.c	time	passes	{{[0-9.]+$}}
// DIRECT-NEXT: a.c	time	code generation	{{[0-9.]+$}}
// DIRECT-NEXT: a.c	time	object	{{[0-9.]+$}}
// DIRECT-NEXT: a.c	stats	functions	2
// DIRECT-NOT:  {{.}}
// REPORT:      a.c	time	front end	{{[0-9.]+$}}
// REPORT-NEXT: a.c	time	read	{{[0-9.]+$}}
// REPORT-NEXT: a.c	time	import	{{[0-9.]+$}}
// BRIDGE-NEXT: a.c	time	write	{{[0-9.]+$}}
// BRIDGE-NEXT: a.c	time	read	{{[0-9.]+$}}
// REPORT-NEXT: a.c	time	passes	{{[0-9.]+$}}
// BRIDGE-NEXT: a.c	time	code generation	{{[0-9.]+$}}
// BRIDGE-NEXT: a.c	time	object	{{[0-9.]+$}}
// LLVM-NEXT:   a.c	time	instruction selection	{{[0-9.]+$}}
// LLVM-NEXT:   a.c	time	export	{{[0-9.]+$}}
// REPORT-NEXT: a.c	stats	functions	2
// LLVM-NEXT:   a.c	time	code generation	{{[0-9.]+$}}
// REPORT-NOT:  {{.}}
// RUN: lamvil -O2 -stats -mllvm -enable-vplan-native-path -c a.c 2>&1 | FileCheck %s --check-prefix=MLLVM
// MLLVM: a.c	stats	file: -mllvm	1
// ASM: .intel_syntax noprefix
// ASM: main:
// DEP-S: a.o: a.c
// ATT: front end: -masm
// ATT: %rbp
// MACOS: lamvil: error: -S for macOS is not supported yet

// RUN: lamvil -O2 -emit-llvm a.c -o - | FileCheck %s --check-prefix=IR
// RUN: lamvil -O1 -emit-llvm a.c -o - | FileCheck %s --check-prefix=IR
// RUN: not lamvil -emit-llvm -flto a.c 2>&1 | FileCheck %s --check-prefix=NOTYET
// IR: define {{.*}}i32 @main
// NOTYET: lamvil: error: -flto is not supported yet

// RUN: echo 'export module m;' > m.cppm && lamvil++ -std=c++20 -c m.cppm
// RUN: not lamvil++ -fno-clang -std=c++20 -c m.cppm 2>&1 | FileCheck %s --check-prefix=MODULE
// RUN: not lamvil++ -fno-clang -std=c++20 --precompile -x c++-module m.cppm 2>&1 | FileCheck %s --check-prefix=MODULE
// MODULE: lamvil: error: a module interface unit is not supported yet

// Diagnostics and exit codes of clang.
// RUN: not lamvil -c a.c -DBAD 2>&1 | FileCheck %s --check-prefix=ERROR
// RUN: not lamvil -stats -c a.c -DBADASM 2>&1 | FileCheck %s --check-prefix=ASMERROR
// ASMERROR: error: invalid instruction mnemonic 'bogus'
// ERROR: a.c:[[#]]:{{.*}} error: use of undeclared identifier 'undeclared'

int printf(const char *, ...);
int sub(int);
#ifdef BAD
int bad = undeclared;
#elif defined(BADASM)
__asm__("bogus");
#endif

__attribute__((noinline)) int get(const int *p, int n) {
  int sum = 0;
  for (int i = 0; i < n; ++i)
    sum += p[i];
  return sum;
}

int main(void) {
  int a[] = {1, 2, 4};
  printf("%d %d\n", sub(42), get(a, 3));
}

// Options that change nothing in clang either, or only permit something, do not need it.
// RUN: lamvil -fno-clang -Werror -O2 -fno-plt -fpermissive -finline-functions -fno-tree-vectorize -fno-gcse -finline-limit=100 -fmax-errors=5 -mfpmath=sse -mcmodel=small -fhosted -fno-branch-count-reg -fno-signed-zeros -ffp-contract=fast -mtls-dialect=gnu2 -no-canonical-prefixes -fconstexpr-depth=1000 -gz=none -frandom-seed=b.c -ffile-reproducible -fwhole-program -fnew-alignment=16 -mno-avx -mno-sse4.1 -mno-popcnt -c b.c
// RUN: lamvil -fno-clang -x c++ -std=c++14 -faligned-new=16 -dM -E /dev/null | grep "__cpp_aligned_new 201606L"
// RUN: not lamvil -fno-clang -fno-weby -c b.c 2>&1 | FileCheck %s --check-prefix=UNKNOWN
// UNKNOWN: -fno-weby is not supported
