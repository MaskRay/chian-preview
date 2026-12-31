// The visibility in the symbol table.
// RUN: %S/Inputs/visibility.sh %s %t -funwind-tables -fasynchronous-unwind-tables
// RUN: %S/Inputs/visibility.sh %s %t -fvisibility=hidden
// RUN: %S/Inputs/visibility.sh %s %t -fvisibility-inlines-hidden
// RUN: %S/Inputs/visibility.sh %s %t -fvisibility=protected -fvisibility-inlines-hidden
// RUN: %S/Inputs/visibility.sh %s %t -fvisibility-inlines-hidden -fno-visibility-inlines-hidden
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
