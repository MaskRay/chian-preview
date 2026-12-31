// Bodies and default arguments do not see what is declared after them.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#include "Inputs/late.h"
int pick(long) { return 1; }
int pick(int) { return 2; }
int later(int, int x) { return x; }
Holder::~Holder() = default;
int call(const Interface &i) { return i.f(); }
// A file that defines a key function "inline" has it and the table, used or not: others may see only the class.
inline int Keyed::f() { return 1; }
inline int Overrides::f() { return 2; }
inline int Table<int>::f() { return 4; }
inline Defaulted::~Defaulted() = default;
// No other file can see the class.
namespace {
struct Unseen { virtual int f(); };
inline int Unseen::f() { return 5; }
} // namespace
int main() { printf("%d %d %d %d\n", late(), later(0), pick(1), call(Named<char>(1))); }
