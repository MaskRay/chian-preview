// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct A { int a = 1, b = 2; int f(int x) { return a + x; } int g(int x) const { return b * x; } virtual int v(int x) { return 100 + x; } int over(int) { return 1; } int over(long) { return 2; } static int s(int x) { return x; } };
struct B { long pad = 5; int c = 3; int h(int x) { return c - x; } virtual int w() { return c; } };
struct C : A, B { int d = 4; int v(int x) override { return 200 + x + d; } int w() override { return d; } };
struct V : virtual A { int e = 6; int v(int x) override { return e + x; } };
typedef int (A::*Fn)(int); using CFn = int (A::*)(int) const;
int A::*data = &A::b; Fn fns[] = {&A::f, &A::v, nullptr}; int C::*cd = &B::c; int (C::*cw)() = &B::w; int (C::*ch)(int) = &C::h;
int A::*none; struct Holder { int x; int A::*p; Fn f; int A::*arr[2]; }; Holder global; Holder part = {3}; Holder full = {1, &A::a, &A::f, {&A::a}};
int apply(A &o, Fn f, int x) { return (o.*f)(x); } Fn choose(bool b) { return b ? &A::f : &A::v; }
int read(const A *o, int A::*p) { return o->*p; }
struct Big { char c; Fn f; }; Fn pass(int, Big b, Fn f, int A::*p) { return p ? b.f : f; }
// Without a definition its address is null when the program runs.
struct Weak {
  [[gnu::weak]] void undefined();
  void defined() {}
};
bool is_defined = &Weak::undefined != nullptr, is_true = &Weak::undefined, is_same = &Weak::undefined == &Weak::defined;
// A member of an anonymous union or structure is one of the class around it.
struct Un { long pad; union { int i; float f; struct { short s; long l; }; }; static constexpr int Un::*in = &Un::i; };
struct DerivedUn : A, Un {};
template <class T> struct Box { int n; union { T t; }; };
int Un::*ui = &Un::i; long Un::*ul = &Un::l; int DerivedUn::*du = &Un::i;
template <auto P> int part_of(const Un &u) { return u.*P; }
template <int Un::*P> struct At {}; int at(At<&Un::i>) { return 1; }
struct Named { int Un::*p; }; template <Named n> int named(const Un &u) { return u.*n.p; }
constexpr int written() { Box<int> b{0, {0}}; b.*(&Box<int>::t) = 5; return b.t; }
static_assert(written() == 5);
void anonymous() {
  DerivedUn u{}; u.i = 7; u.l = 8;
  printf("%d %ld %d %d\n", u.*ui, u.*ul, u.*du, u.*Un::in);
  printf("%d %d %d %d\n", part_of<&Un::i>(u), at(At<&Un::i>()), named<Named{&Un::i}>(u), int(__builtin_bit_cast(long, &Un::l)));
}
// A null pointer to a data member in a union, which is -1.
struct InUnion { union { char c = 0; int A::*p; struct { int A::*q[2]; } s; }; };
constexpr InUnion unionOf(int k) { InUnion u; if (k) u.p = nullptr; else u.s = {{&A::b, nullptr}}; return u; }
constexpr InUnion null_member = unionOf(1); constinit InUnion null_element = unionOf(0);
// A class inside of another one is complete in front of it, where the members of the outer one have no offsets yet.
// As glaze describes a type.
template <class P> struct Names { P first, second; };
template <class P> constexpr Names<P> names(P a, P b) { return {a, b}; }
template <class T> constexpr auto pointerToTwo() { return &T::two; }
struct Described {
  int one, two;
  struct Meta {
    static constexpr auto direct = Names<int Described::*>{&Described::one, &Described::two};
    static constexpr auto made = names(&Described::two, &Described::one);
    // Nor do they where a function makes the pointer, or where the value of another variable is read.
    static constexpr auto called = pointerToTwo<Described>();
    static constexpr auto copied = called;
    static constexpr Names<int Described::*> part = {&Described::one, called};
    static constexpr auto of_part = part.second;
    static constexpr int count = called ? 3 : 4;
    int array[count];
  };
  static constexpr auto inside = pointerToTwo<Described>();
};
void described() { const Described d{10, 20}; printf("%d %d %d %d\n", d.*Described::Meta::direct.first, d.*Described::Meta::direct.second, d.*Described::Meta::made.first, d.*Described::Meta::made.second);
  printf("%d %d %d %d %d %d\n", d.*Described::Meta::called, d.*Described::Meta::copied, d.*Described::Meta::part.second, d.*Described::Meta::of_part, int(sizeof(Described::Meta::array) / sizeof(int)), d.*Described::inside); }
int main() {
  described();
  printf("%d %d %d\n", null_member.p == nullptr, null_element.s.q[0] == &A::b, null_element.s.q[1] == nullptr);
  anonymous();
  printf("%d%d%d%d\n", is_defined, is_true, is_same, &Weak::defined != nullptr);
  A a; C c; V v; const A ca;
  printf("%d %d %d\n", a.*data, c.*data, c.*cd); a.*data = 9; printf("%d %d\n", a.b, read(&a, &A::b));
  printf("%d %d %d %d\n", (a.*fns[0])(5), (a.*fns[1])(5), (c.*fns[1])(5), apply(v, &A::v, 1));
  printf("%d %d %d\n", (c.*cw)(), (c.*ch)(1), ((&c)->*ch)(2)); CFn cf = &A::g; printf("%d\n", (ca.*cf)(7));
  printf("%d %d %d %d\n", none == nullptr, global.p == 0, global.f == nullptr, !global.arr[1]);
  printf("%d %d %d %d %d\n", part.p == nullptr, part.arr[0] == nullptr, full.arr[0] == &A::a, full.arr[1] == 0, full.p != &A::b);
  Holder local = {}; Holder *n = new Holder(); printf("%d %d %d\n", !local.p, !n->p, !n->f); delete n;
  Fn f = choose(true), g = choose(false); printf("%d %d %d %d\n", f == &A::f, g == &A::v, f == g, f != fns[0]);
  if (f) printf("set\n"); if (!fns[2]) printf("null\n"); f = 0; printf("%d\n", f ? 1 : 0);
  int (C::*up)(int) = fns[0]; printf("%d %d\n", (c.*up)(3), up == fns[0]); Fn down = static_cast<Fn>(up); printf("%d\n", (a.*down)(3));
  int (A::*o)(long) = &A::over; printf("%d\n", (a.*o)(1)); int (*st)(int) = &A::s; printf("%d\n", st(8));
  int B::*bp = nullptr; int C::*cp = bp; printf("%d %zu %zu\n", cp == nullptr, sizeof(cp), sizeof(f));
  Big big{'x', &A::v}; printf("%d\n", (a.*pass(1, big, &A::f, &A::a))(1)); printf("%d\n", (a.*pass(1, big, &A::f, nullptr))(1));
  int (A::*const *pf)(int) = fns; printf("%d\n", (a.**pf)(2)); int A::*q = c.d ? &A::a : nullptr; printf("%d\n", c.*q);
}
