// Bodies and default arguments do not see what is declared after them.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: %S/Inputs/compare.sh main.cpp ./out
//--- main.cpp
extern "C" int printf(const char *, ...);
#include "late.h"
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
//--- late.h
#pragma GCC system_header
int pick(long);
int later(int, int = pick(1));
inline int late() { return pick(1) * 10 + later(0); }
int pick(int);
struct later_tag { int x; };
// Defined without a use.
template <class T> int specialized(T) { return 1; }
template <> int specialized(long) { return 2; }
template <class T> int specialized_variable = 1;
template <> int specialized_variable<long> = 2;
template <class T> struct Specialized { static int variable; int function(); };
template <> int Specialized<long>::variable = 3;
template <> int Specialized<long>::function() { return 4; }
extern const int constant = 5;
// Nothing names the class behind the definition of its destructor, which makes that inline.
struct Pointer {
  int *p = nullptr;
  ~Pointer();
};
struct Holder {
  Pointer p;
  virtual ~Holder();
};
inline Pointer::~Pointer() { delete p; }
// Emitting g reads the specialization of f, which the virtual table has used by then.
struct Interface {
  virtual int f() const = 0;
};
template <class T> struct Special : Interface {
  int f() const { return 5; }
  virtual int g() const { return 6; }
};
template <> inline int Special<char>::g() const { return 7; }
template <class T> struct Named : Special<T> {
  Named(int) {}
};
template <> inline int Special<char>::f() const { return 8; }
// The key functions are defined behind the header. The second is virtual by the base.
struct Keyed { virtual int f(); };
struct Overrides : Keyed { int f(); };
// An explicit specialization is no template.
template <class T> struct Table {};
template <> struct Table<int> { virtual int f(); };
struct Defaulted { virtual ~Defaulted(); };
// Also defined here, where nothing needs the class.
struct Behind { virtual int behind(); };
inline int Behind::behind() { return 3; }
