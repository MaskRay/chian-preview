// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// Placeholders with constraints, constexpr in declarations, handlers of functions, ambiguous names, static members
extern inline int n;
int use_n() { return n; }
namespace {
struct Hidden {};
} // namespace
inline int fine;
extern inline int later;
int use_later() { return later; }
inline int later = 1;
struct C1 {
  C1(int a, int b);
};
C1::C1(int a, int b) try { int c; } catch (int a) { // expected-error {{redefinition of 'a}}
  ++c; // expected-error {{use of undeclared identifier 'c}}
}
void try_in_local(int i) {
  struct S {
    void g() try {
    } catch (int i) {
    }
  };
  try {
  } catch (int i) {
    int i; // expected-error {{redefinition of 'i}}
  }
}
struct V {
  int f();
  int x;
};
struct W {
  int g();
  int y;
};
struct B : public virtual V, public W {
  int f();
  int x;
  int g();
  int y;
};
struct C : public virtual V, public W {};
struct D : public B, public C {
  void glorp();
};
void D::glorp() {
  x++;
  f();
}
void D::missing() {} // expected-error {{out-of-line definition of 'missing' does not match any declaration in 'D}}
void glorp(D &d) { d.y++; } // expected-error {{member 'y' found in multiple base classes of different types}}
void glorp2(D &d) { d.g(); } // expected-error {{member 'g' found in multiple base classes of different types}}
struct S {
  typedef struct A {
  } A;
  typedef struct E E;
};
struct S2 {
  struct C {};
  typedef struct C OtherC;
  typedef OtherC C;
};
struct Base {};
struct PA : Base {
private:
  PA() = default;
};
struct PB : Base {
  explicit PB() = default;
};
struct PC : Base {
  explicit PC() {}
};
PA pa = {}; // expected-error {{calling a private constructor of class 'PA}}
PB pb = {}; // expected-error {{chosen constructor is explicit in copy-initialization}}
PB pb2{};
PB pb3;
void take(PB);
void taken() { take({}); } // expected-error {{no matching function for call to 'take}}
PC pc = {}; // expected-error {{chosen constructor is explicit in copy-initialization}}
template <class T> void f0();
void f0<int>(); // expected-error {{template specialization requires 'template<>}}
template <class T> T g0(T);
int g0(int);
namespace N {
int g0(int);
}
void over() {
  int (*p)(int) = g0;
  float (*q)(float) = g0;
}
void over2() {
  using namespace N;
  int (*p)(int) = g0; // expected-error {{address of overloaded function 'g0' is ambiguous}}
}
void over3() {
  using namespace N;
  float (*q)(float) = g0;
}
struct NC {
  constexpr NC() = default;
  NC(const NC &);
  constexpr NC(NC &&) = default;
  int n = 42;
};
NC::NC(const NC &) = default;
constexpr NC nc1 = NC(NC());
constexpr NC nc2 = nc1; // expected-error {{constexpr variable 'nc2' must be initialized by a constant expression}}
struct VC {
  VC();
};
struct FC {
  friend constexpr VC::VC(); // expected-error {{constexpr declaration of 'VC' follows non-constexpr declaration}}
};
struct CB {
  int : 2 = 1; // expected-error {{anonymous bit-field cannot have a default member initializer}}
  int b, [[]] : 0; // expected-error {{an attribute list cannot appear here}}
  int j, [[]] k; // expected-error {{an attribute list cannot appear here}}
};
struct CC {
  template <class C> virtual void g(C); // expected-error {{'virtual' cannot be specified on member function templates}}
};
template <class T>
concept Large = sizeof(T) > 1;
template <class T, int N>
concept LargerThan = sizeof(T) > N;
Large auto i1 = 'a'; // expected-error {{deduced type 'char' does not satisfy 'Large}}
LargerThan<10> auto i2 = 10; // expected-error {{deduced type 'int' does not satisfy 'LargerThan<10>}}
Large auto i3 = 1;
const Large auto &i4 = i3;
void ld() {
  Large auto i5 = 'b'; // expected-error {{deduced type 'char' does not satisfy 'Large}}
  Large decltype(auto) i6 = 'b'; // expected-error {{deduced type 'char' does not satisfy 'Large}}
  for (Large auto c : "abc") { // expected-error {{deduced type 'char' does not satisfy 'Large}}
  }
}
Large auto t1() { return 'a'; } // expected-error {{deduced type 'char' does not satisfy 'Large}}
Large auto t2() { return 1; }
Large auto t3() -> void; // expected-error {{function with trailing return type must specify return type 'auto', not}}
Large auto t4(int x) {
  if (x)
    return 1;
  return 2;
}
template <Large auto X> struct LA {};
LA<1> la;
LA<'c'> lc; // expected-error {{constraints not satisfied for}}
void lam() {
  auto l = [](Large auto x) -> Large auto { return x; };
  l(1);
  auto m = []() -> Large auto { return 'c'; }; // expected-error {{deduced type 'char' does not satisfy 'Large}}
}
struct T1 {
  int m;
  static auto f() -> decltype(m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto g() -> decltype(this->m); // expected-error {{'this' cannot be used in a static member function declaration}}
  static int i() noexcept(noexcept(m + 2)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  auto h() -> decltype(m);
  static auto ok() -> decltype(T1::m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
};
int operator""_x1(unsigned long long);
int big = 90000000000000000000000000000000000000000000000_x1; // expected-error {{integer literal is too large to be represented in any integer type}}
int operator""_x2(const char *);
int big2 = 90000000000000000000000000000000000000000000000_x2;
template <class T = char> struct G0 {
  G0(T);
  G0() {}
};
template <class T> struct G1 {
  G1(T);
};
G1 g1(0), g2('c'); // expected-error {{template arguments deduced as 'G1<int>' in declaration of 'g1' and deduced as 'G1<char>' in declaration of 'g2}}
static G1 g4; // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'G1}}
extern G1 g5; // expected-error {{declaration of variable 'g5' with deduced type 'G1}}
G1 g6(0), g7(1);
namespace constexpr_again {
void f1();
constexpr void f1(); // expected-error {{constexpr declaration of 'f1' follows non-constexpr declaration}}
constexpr int f2();
int f2(); // expected-error {{non-constexpr declaration of 'f2' follows constexpr declaration}}
constexpr int f2() { return 1; }
int f3();
constexpr int f3() { return 1; } // expected-error {{constexpr declaration of 'f3' follows non-constexpr declaration}}
struct A {
  int g();
  constexpr int h() const;
  static int i();
  A();
  constexpr A(int);
  friend constexpr int f4();
};
constexpr int A::g() { return 1; } // expected-error {{constexpr declaration of 'g' follows non-constexpr declaration}}
int A::h() const { return 1; } // expected-error {{non-constexpr declaration of 'h' follows constexpr declaration}}
constexpr int A::i() { return 1; } // expected-error {{constexpr declaration of 'i' follows non-constexpr declaration}}
constexpr A::A() {} // expected-error {{constexpr declaration of 'A' follows non-constexpr declaration}}
A::A(int) {} // expected-error {{non-constexpr declaration of 'A' follows constexpr declaration}}
int f4(); // expected-error {{non-constexpr declaration of 'f4' follows constexpr declaration}}
template <class T> int t1();
template <class T> constexpr int t1(); // expected-error {{constexpr declaration of 't1' follows non-constexpr declaration}}
template <class T> constexpr int t2();
template <class T> int t2(); // expected-error {{non-constexpr declaration of 't2' follows constexpr declaration}}
template <> constexpr int t1<int>() { return 1; }
template <> int t2<int>() { return 1; }
consteval int c1();
constexpr int c1(); // expected-error {{constexpr declaration of 'c1' follows consteval declaration}}
constexpr int c2();
consteval int c2(); // expected-error {{consteval declaration of 'c2' follows constexpr declaration}}
int c3();
consteval int c3(); // expected-error {{consteval declaration of 'c3' follows non-constexpr declaration}}
struct B {
  constexpr ~B();
  ~B() = default; // expected-error {{destructor cannot be redeclared}}
};
template <class T> struct C {
  int f();
  constexpr int g();
};
int u = C<int>().f() + C<int>().g();
extern const int v1;
constexpr int v1 = 1;
constexpr int v2 = 1;
extern const int v2;
struct D {
  int m;
  static auto f() -> decltype(D::m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto g() -> decltype(m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
};
struct D2 {
  int m;
  static int h() noexcept(noexcept(m)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto i() -> decltype(&D2::m);
  static decltype(m) j();
  static int k(int (*)[sizeof(m)]);
  static int l() noexcept(noexcept(D2::m)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
};
} // namespace constexpr_again
namespace names_of_blocks {
template <class A, class B>
concept same = __is_same(A, B);
template <class T> struct V {
  typedef T *It;
  It begin();
};
template <class A, class B> struct P {
  A a;
  B b;
};
template <class A, class B> P<A, B> make(A, B);
template <class C, class D> void f(C c, D d) {
  using I = typename C::It;
  using O = typename D::It;
  same<P<I, O>> auto r = make(c.begin(), d.begin());
  {
    using Q = I;
    same<Q> auto s = c.begin();
    same<int> auto n = 1;
    auto l = [&](auto x) {
      same<Q> auto y = c.begin();
      same<decltype(x)> auto z = x;
    };
    l(1);
  }
}
void g() {
  f(V<int>(), V<long>());
  using X = int;
  same<X> auto a = 1;
  struct L {};
  same<L> auto b = L();
}
template <class A> void h(A a) {
  constexpr int N = sizeof(A);
  same<A> auto x = a;
  same<V<char[N]>> auto y = V<char[N]>();
}
void k() {
  h(1);
  using X = int;
  same<X> auto a = 1L; // expected-error {{deduced type 'long' does not satisfy 'same<X>}}
  auto l = [&](auto x) { same<X> auto y = x; }; // expected-error {{deduced type 'char' does not satisfy 'same<X>}}
  l('a');
}
} // namespace names_of_blocks
