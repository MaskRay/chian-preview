// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// Default arguments in blocks that read a constant of the function. The body of the function is freed early, so this
// has to be a small file.
extern "C" int printf(const char *, ...);
int f(int a, int b) { return a * 10 + b; }
int first() {
  constexpr int k = 5;
  int f(int, int = k);
  int f(int = k + 1, int);
  return f();
}
int second() {
  const int k = 2;
  int f(int, int = k);
  return f(1);
}
int main() { printf("%d %d\n", first(), second()); }
