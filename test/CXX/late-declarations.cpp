// Bodies and default arguments do not see what is declared after them.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#include "Inputs/late.h"
int pick(long) { return 1; }
int pick(int) { return 2; }
int later(int, int x) { return x; }
Holder::~Holder() = default;
int call(const Interface &i) { return i.f(); }
int main() { printf("%d %d %d %d\n", late(), later(0), pick(1), call(Named<char>(1))); }
