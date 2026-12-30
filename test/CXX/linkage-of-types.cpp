// What has a type that only this file can name is local to it, also behind pointers and as an argument of a template.
// RUN: %S/Inputs/compare.sh %s %t
template <class T> struct Box {
  T *p;
};
template <class T> void take(T) {}
namespace {
struct A {
  int v;
};
enum E { e };
template <class T> struct Instance {};
namespace nested {
int variable;
static int function() { return ++variable; }
} // namespace nested
} // namespace
int call() { return nested::function(); }
int zero;
struct {
  int a;
} unnamed;
enum { e1 } unnamed_enum;
typedef struct {
  int a;
} Named;
using Alias = struct {
  int a;
};
A object = {zero}, *pointer, array[2];
Box<A> box;
int A::*member;
E enumerator;
Instance<int> instance;
Named named;
Alias alias;
Box<Named> box_of_named;
void (*function)(A);
void f1(A) {}
void f2(A *) {}
void f3(const Box<A> &) {}
A f4() { return A(); }
void f5(int A::*) {}
void f6(void (*)(E)) {}
void f7(Named) {}
void f8(Alias) {}
auto f9() { return A(); }
extern "C" void in_c(A) {}
extern "C" A object_of_c;
A object_of_c;
inline void f10(A) {}
struct S {
  enum { a };
  struct {
    int b;
  } c;
  static A object;
  S(A);
  void m1(A);
  A m2();
  void m3(decltype(a)) {}
  void m4(decltype(c)) {}
  // Defined in the class, a specialization is inline.
  template <class T> int m5(T) { return 1; }
  template <> int m5(int) { return 2; }
};
A S::object;
S::S(A) {}
void S::m1(A) {}
A S::m2() { return A(); }
// Each contains the one before twice.
template <int N> struct Chain {
  using type = void (*)(typename Chain<N - 1>::type, typename Chain<N - 1>::type);
};
template <> struct Chain<0> {
  using type = void (*)(A);
};
void f11(Chain<40>::type) {}
int main() {
  f11(nullptr);
  f1(object), f2(pointer), f3(box), f4(), f5(member), f6(nullptr), f10(array[0]), take(object), take(S::a),
      take(&instance);
  S s(object);
  s.m1(S::object), s.m2(), s.m3(S::a), s.m4(s.c), take(s.c);
  return s.m5(1) - 2 + unnamed.a + unnamed_enum + enumerator + (function != 0);
}
