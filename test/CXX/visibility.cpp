// The visibility in the symbol table.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: sh compare.sh -funwind-tables -fasynchronous-unwind-tables
// RUN: sh compare.sh -fvisibility=hidden
// RUN: sh compare.sh -fvisibility-inlines-hidden
// RUN: sh compare.sh -fvisibility=protected -fvisibility-inlines-hidden
// RUN: sh compare.sh -fvisibility-inlines-hidden -fno-visibility-inlines-hidden
//--- main.cpp
#define V(x) __attribute__((visibility(#x)))
inline int plain() { static int local; return ++local; }
int outside() { return plain(); }
V(default) inline int shown() { return 1; }
inline int declared();
template <class T> int implicit(T) { return sizeof(T); }
template <class T> inline int made(T) { return 1; }
template int made(int);
template int made(long);
extern template int made(char);
template <> inline int made(short) { return 3; }
struct A {
  A();
  virtual ~A() {}
  virtual int f() { return 1; }
  int g();
  static int s() { return 2; }
  int n;
};
struct B { virtual int h() { return 2; } int m; };
struct C : A, B { int h() override { return 3; } int f() override; };
int C::f() { return 4; }
inline int A::g() { return n; }
A::A() {}
template <class T> struct T1 {
  int f() { return 1; }
  int g();
  template <class U> int h(U) { return 1; }
  struct I { int i() { return 2; } };
};
template <class T> int T1<T>::g() { return 5; }
template struct T1<int>;
extern template struct T1<char>;
struct V(default) Shown { int f() { return 1; } struct Inner { int g() { return 2; } }; };
struct V(hidden) Hidden : B { virtual ~Hidden(); int h() override; };
struct Second { virtual int k(); };
struct V(hidden) Thunks : B, Second { int k() override; };
int Hidden::h() { return 7; }
Hidden::~Hidden() {}
int Thunks::k() { return 8; }
extern "C" inline int c_name() { return 1; }
constexpr int constant(int i) { return i; }
#pragma GCC visibility push(default)
inline int pushed() { return 9; }
#pragma GCC visibility pop
inline int variable = outside();
namespace V(default) named { inline int f() { return 1; } }
__attribute__((gnu_inline)) inline int gnu() { return 1; }
// Without "inline" it says nothing.
__attribute__((gnu_inline)) int gnu_only() { return 1; }
int (*pointer)(int) = constant;
int use(int i) {
  auto l = [](auto x) { return x + 1; };
  int (*p)(int) = l;
  C c;
  return shown() + implicit(1) + made(1) + made('a') + made(short(1)) + A::s() + c.g() + T1<long>().f() +
         T1<long>().g() + T1<char>().f() + T1<int>().h(1) + T1<long>::I().i() + Shown().f() + Shown::Inner().g() +
         c_name() + pushed() + variable + named::f() + p(i) + l(2L);
}
// The attribute of a class or a namespace does not matter to inline members, one of their own does.
#pragma GCC visibility push(default)
struct Pushed {
  int f() { return 1; }
  int g();
  V(default) int h() { return 1; }
};
template <class T> int pushed_template(T) { return 1; }
#pragma GCC visibility pop
int Pushed::g() { return 2; }
struct V(protected) Protected { int f() { return 1; } };
template <class T> struct V(default) ShownTemplate {
  int f() { return 1; }
  template <class U> int g(U) { return 1; }
};
struct Members { template <class T> V(default) int f(T) { return 1; } };
int use_attributes() {
  return Pushed().f() + Pushed().g() + Pushed().h() + pushed_template(1) + Protected().f() + ShownTemplate<int>().f() +
         ShownTemplate<int>().g(1) + Members().f(1);
}
// The pragma is also about a later declaration, if none before has named a visibility.
void redeclared();
extern int redeclared_variable;
V(hidden) void says_hidden();
void pushed_hidden();
#pragma GCC visibility push(default)
void redeclared() {}
int redeclared_variable = 1;
void says_hidden() {}
#pragma GCC visibility pop
#pragma GCC visibility push(hidden)
void pushed_hidden();
#pragma GCC visibility pop
void pushed_hidden() {}
// Attributes in front of extern "C" are about one simple declaration behind it, and about nothing else.
V(hidden) extern "C" void c_hidden() {}
V(hidden) extern "C" extern "C" int c_first = 1, c_second = 2;
V(hidden) extern "C" __attribute__((weak)) void c_weak() {}
V(hidden) extern "C" { void c_braced() {} }
V(hidden) extern "C++" template <class T> int linked(T) { return 1; }
template int linked(int);
// The strictest of the template arguments, the class and the function around it counts.
int other();
enum class V(hidden) HiddenEnum { a };
struct Plain {};
V(hidden) inline int guarded = other();
V(protected) inline int with_static() {
  static int x = other();
  return x;
}
struct V(hidden) Thread { static thread_local int t; };
thread_local int Thread::t = other();
template <class T> int limited(T) { static int n; return ++n; }
template <class T> V(default) int limited_default = sizeof(T);
template <auto> int by_value() { return 1; }
template <HiddenEnum> int by_type() { return 1; }
template <template <class> class> int by_template() { return 1; }
template <class T> struct Outer {
  static int s;
  int m() { return 1; }
  virtual int v() { return 1; }
  struct Inner { int n() { return 1; } };
};
template <class T> int Outer<T>::s = 1;
template <class T> struct V(hidden) HiddenOuter : Outer<T> {};
Hidden typed_variable;
int use_limits() {
  return guarded + with_static() + Thread::t + limited(Hidden()) + limited(Plain()) + limited(Outer<Hidden *>()) +
         limited_default<Hidden> + by_value<HiddenEnum::a>() + by_value<&typed_variable>() +
         by_type<HiddenEnum::a>() + by_template<HiddenOuter>() + Outer<int(Hidden)>().v() +
         Outer<Hidden>::Inner().n();
}
// The attribute of an explicit instantiation or specialization counts more than the arguments, if it is the first one.
template struct V(default) Outer<Plain>;
template struct V(default) Outer<HiddenEnum>;
template struct V(hidden) Outer<char>;
extern template struct V(hidden) Outer<short>;
template struct V(default) Outer<short>;
template <> V(default) int Outer<Hidden[2]>::m() { return 2; }
template <> struct V(default) Outer<Hidden[3]> { void m(); };
void Outer<Hidden[3]>::m() {}
template V(default) int limited(HiddenEnum);
template int limited(char) V(hidden);
template V(hidden) int limited_default<char>;
// type_visibility is about tables and template arguments, but not about members.
#define TV(x) __attribute__((type_visibility(#x)))
#define BODY { virtual void f(); static int s; }
struct TV(hidden) HiddenType BODY; void HiddenType::f() {} int HiddenType::s;
struct TV(default) V(hidden) ShownType BODY; void ShownType::f() {} int ShownType::s;
enum TV(hidden) HiddenTypeEnum { hidden_type };
template <class> struct TV(hidden) HiddenTypeTemplate {};
template int limited(HiddenType);
template int limited(ShownType);
template int limited(HiddenTypeEnum);
template int by_template<HiddenTypeTemplate>();
template struct Outer<HiddenType>;
template struct TV(default) Outer<HiddenType *>;
template <> struct TV(default) Outer<Hidden[4]> { virtual void v(); };
void Outer<Hidden[4]>::v() {}
namespace types TV(default) {
struct S BODY; void S::f() {} int S::s;
struct V(protected) P BODY; void P::f() {} int P::s;
void not_a_type() {}
#pragma GCC visibility push(hidden)
namespace inner TV(protected) { struct S BODY; void S::f() {} int S::s; }
#pragma GCC visibility pop
}
namespace both V(protected) TV(hidden) { struct S BODY; void S::f() {} int S::s; }
namespace both { struct Again BODY; void Again::f() {} int Again::s; }

#include "visibility.h"
void use_header() { in_header::V<int>().f(); }
//--- visibility.h
#pragma GCC system_header
// A declaration that is read later keeps the visibility of its namespace, also behind a parse that is taken back, as
// that of "A<T> >" is.
namespace in_header __attribute__((visibility("default"))) {
template <class T> struct A {};
template <class T, class U = A<T> > struct V {
  void f() {}
};
}
//--- compare.sh
# compare.sh OPTION...: the symbols in the object have the same visibility as those of clang.
set -e
symbols() { readelf -sW "$1" | awk '$8 ~ /^_Z|^c_/ && $5 != "LOCAL" { print $8, $6 }' | sort; }
clang++ -w -std=c++20 "$@" -c main.cpp -o clang.o
lamvil++ -fno-clang -w -std=c++20 "$@" -c main.cpp -o lamvil.o
symbols clang.o > clang.txt
symbols lamvil.o | diff clang.txt -
