// In X x = 5; the constructor is called on the line of the initializer, not on that of the name.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// RUN: lamvil++ -fno-clang -std=c++20 -g -c %s -o %t.o && llvm-dwarfdump --debug-line %t.o | FileCheck %s
// The function that runs `length`'s initializer belongs to the main file.
// RUN: lamvil++ -fno-clang -std=c++20 -g -S %s -o - | FileCheck %s --check-prefix=FILES
// FILES: .file 0
// FILES-NOT: .file 1
extern "C" int printf(const char *, ...);
int length = printf("");
struct X {
  int line;
  X(int, int line = __builtin_LINE()) : line(line) {}
  X(char, char, int line = __builtin_LINE()) : line(line) {}
};
struct Y {
  int line;
  Y(const X &, int line = __builtin_LINE()) : line(line) {}
};
X result() {
  return
    5;
}
int main() {
  X a
    = 5;
  // CHECK: 0x{{[0-9a-f]+}} [[#@LINE-1]] 7
  X b
    = {'1', '2'};
  const X &c
    = 5;
  Y d
    = a;
  X e[2]
    = {1,
       2};
  X f
    = X(1);
  printf("%d %d %d %d %d %d %d %d\n", a.line, b.line, c.line, d.line, e[0].line, e[1].line, f.line, result().line);
}
