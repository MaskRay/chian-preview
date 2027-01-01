// Which constructors and conversion functions make an object of one class out of one of another.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
#include <initializer_list>
extern "C" int printf(const char *, ...);
int n(int k) { printf(" %d", k); return k; }
#define P(x) (printf("%s:", #x), (void)(x), printf("\n"))
struct Raw {}; template <class T> T &one() { static T t{Raw()}; return t; } template <class T> T make() { return T{Raw()}; } template <class T> void take(T) {}
template <class T> T &&moved(T &t) { return static_cast<T &&>(t); }
namespace conditional {
struct C { explicit C(Raw) {} C(const C &) { n(1); } }; struct Moves { operator const C &&() const { n(2); return moved(one<C>()); } }; struct Refers { operator const C &() const { n(3); return one<C>(); } };
struct ToInt { operator int &&() const { static int i = 5; return moved(i); } };
struct D { explicit D(Raw) {} }; struct E { explicit E(Raw) {} E(const D &) = delete; operator D() const { n(4); return D(Raw()); } };
struct F { explicit F(Raw) {} F(const D &) { n(5); } operator D &() const = delete; };
// The template fits better than the copy constructor that the other one deletes.
struct M { M() {} template <class U> M(U &&) { n(8); } M(M &&) { n(9); } };
// No operand can be copied to the type of the other one, so that both become int.
struct X { X() {} explicit X(const X &) { n(10); } operator int() const { return n(11); } }; struct XD : X {}; struct NC { NC() {} NC(const NC &) = delete; operator int() const { return n(12); } };
void run() {
  const C c{Raw()}; Moves m; Refers r; D d{Raw()}; E e{Raw()}; F f{Raw()}; const int i = 3; ToInt t; bool yes = true, no = false;
  P(yes ? c : m); P(no ? c : m); P(yes ? c : r); P(no ? c : r); P(yes ? e : d); P(no ? e : d); P(yes ? f : d); P(no ? f : d);
  const int &same = yes ? i : t; printf("%d\n", &same == &i);
  struct T { T() {} T(const T &) { n(6); } T(T &&) { n(7); } } o; const T co;
  P(T(yes ? moved(o) : co)); P(T(no ? moved(o) : co)); P(T(yes ? co : moved(o))); P(T(no ? co : moved(o))); P(T(yes ? moved(o) : o)); P(T(yes ? moved(o) : moved(co)));
  M p; const M cp;
  P(yes ? moved(cp) : p); P(no ? moved(cp) : p); P(yes ? p : moved(cp)); P(no ? p : moved(cp));
  X x; const X cx; XD xd; const XD cxd; NC nc; const NC cnc;
  P(yes ? x : cx); P(no ? x : cx); P(yes ? moved(cx) : x); P(no ? moved(cx) : x); P(yes ? xd : cx); P(no ? xd : moved(cx)); P(yes ? cxd : x); P(no ? cnc : nc); P(yes ? moved(cnc) : nc);
}
} // namespace conditional
namespace lists {
struct L { explicit L(Raw) {} L(const L &) {} L(std::initializer_list<L>) { n(1); } }; struct FromL { FromL(L) { n(2); } }; void f(L) { n(3); } void f(const std::initializer_list<int> &) { n(4); }
struct Ex { explicit Ex(Raw) {} explicit Ex(const Ex &) {} }; struct Any { Any(const Ex &) { n(5); } }; void g(Ex) { n(6); } void g(Any) { n(7); }
struct Mut { explicit Mut(Raw) {} Mut(Mut &) { n(8); } }; struct AnyMut { AnyMut(const Mut &) { n(9); } }; void h(Mut) { n(10); } void h(AnyMut) { n(11); }
struct Gives { operator int &() const { static int i; return i; } }; void i(int &) { n(12); } void i(long) { n(13); }
struct Obj { explicit Obj(Raw) {} }; void j(Obj) { n(14); } void j(Obj &&) { n(15); } template <class T> void j(std::initializer_list<T>) { n(16); } void k(Obj &&) { n(17); } template <class T> void k(std::initializer_list<T>) { n(18); }
void run() { L l{Raw()}; Ex e{Raw()}; Mut m{Raw()}; const Mut cm{Raw()}; Obj o{Raw()}; P(f({l})); P(g({e})); P(h({m})); P(h({cm})); P(i({Gives()})); P(j({make<Obj>()})); P(j({moved(o)})); P(k({moved(o)})); }
} // namespace lists
namespace results {
struct C { explicit C(Raw) {} C(const C &) { n(1); } C(C &&) { n(2); } }; void f(const C &&) { n(3); } void f(const C &) { n(4); }
struct Moves { operator const C &&() const { n(5); return moved(one<C>()); } }; struct Value { operator C() const { n(6); return C(Raw()); } }; struct Refers { operator C &() const { n(7); return one<C>(); } };
typedef int Fn(int); struct ToFn { operator Fn &() const { return n; } }; void g(Fn &&) { n(8); } void g(Fn &) { n(9); }
struct T; struct FromT { explicit FromT(Raw) {} FromT(const T &) { n(10); } }; struct T { operator const FromT() { n(11); return FromT(Raw()); } operator const FromT &&() const { n(12); return moved(one<FromT>()); } }; void h(FromT &&) { n(13); }
void run() { P(f(Moves())); P(f(Value())); P(f(Refers())); P(g(ToFn())); T t; const T ct; P(h(t)); P(h(ct)); FromT &&r = t; P(static_cast<FromT &&>(t)); }
} // namespace results
namespace by_value {
struct A { explicit A(Raw) {} template <class U> A(U &) { n(1); } template <class U> A(U) { n(2); } }; struct FromA { FromA(A) { n(3); } }; void f(FromA) {}
struct B { explicit B(Raw) {} template <class U> B(U, int = 0) { n(4); } }; struct DB : B { DB() : B(Raw()) {} };
void run() { A a{Raw()}; const A c{Raw()}; B b{Raw()}; DB db; P(take<A>(a)); P(take<A>(c)); P(f(a)); P(A(moved(a))); P(B(b)); P(B(db)); P(B(1)); }
} // namespace by_value
namespace itself {
struct B { explicit B(Raw) {} template <class U> operator U() { n(1); return U(Raw()); } }; struct FromB { FromB(B) { n(2); } }; void f(B) { n(3); }
struct D : B { D() : B(Raw()) {} };
void run() { B x{Raw()}; D d; P(f({x})); P(FromB({x})); P(B{x}); P(B(x)); P(f({d})); P(B{d}); B a{x}, b = {x}, c = x; }
} // namespace itself
namespace explicit_functions {
struct B { explicit B(Raw) {} B(const B &) { n(1); } }; struct M { explicit M(Raw) {} M(const M &) { n(2); } M(M &&) { n(3); } }; struct X { explicit X(Raw) {} explicit X(const X &, int = 0) { n(4); } };
template <class T> struct Both { explicit operator T &() const { n(5); return one<T>(); } explicit operator T &&() const { n(6); return moved(one<T>()); } };
template <class T> struct Mixed { explicit operator const T &() const { n(7); return one<T>(); } operator T &&() const { n(8); return moved(one<T>()); } };
template <class T> struct Value { explicit operator T() const { n(9); return T(Raw()); } }; template <class T> struct Moves { operator T &&() const { n(10); return moved(one<T>()); } };
template <class T> struct Explicit { explicit operator T &&() const { n(11); return moved(one<T>()); } }; struct Base : B { Base() : B(Both<B>()) {} }; struct Holds { X x; }; void f(Holds) { n(12); }
Value<B> v; B g() { return {v}; } void h(const B &) { n(13); }
void run() {
  P(B(Both<B>())); P(B{Both<B>()}); P(new B(Both<B>())); P(static_cast<B>(Both<B>())); P(Base()); P(B(Mixed<B>())); P(take<B>(Mixed<B>())); P(take<B>({Mixed<B>()}));
  P(M(Explicit<M>())); P(M{Explicit<M>()}); P(M(Value<M>())); P(take<X>(Moves<X>())); P(f({Moves<X>()})); X x = Moves<X>(); Holds o{Moves<X>()}; printf("\n");
  B b = {v}; const B &r = {v}; P(g()); P(B{v}); P(h(B(v)));
}
} // namespace explicit_functions
namespace assigned {
struct ToInt { explicit operator int() const { return n(1); } }; struct ToBool { explicit operator bool() const { return n(2); } }; enum class Byte : unsigned char {};
void run() { int i; bool b; Byte c; P(i = {ToInt()}); P(b = {ToBool()}); P(c = {}); c = {7}; printf("%d\n", int(c)); }
} // namespace assigned
int main() {
  conditional::run();
  lists::run();
  results::run();
  by_value::run();
  itself::run();
  explicit_functions::run();
  assigned::run();
}
