// Constants that a declaration needs, also if nothing uses it.
// RUN: %S/Inputs/verify.py %s -std=c++20

namespace static_members {
int g();
int n;
constexpr int f(int i) { return i; }
struct S {
  static const int a = g(); // expected-error {{in-class initializer for static data member is not a constant expression}}
  static const int b = n; // expected-error {{in-class initializer for static data member is not a constant expression}}
  static const int c = 1 / 0; // expected-error {{in-class initializer for static data member is not a constant expression}}
  static const int d = f(3), e = d + sizeof(S *), h = (int)1.5, i = {}, j{3};
  static const bool k = &n != nullptr, l = d > e;
  static const int m = true ? 1 : throw 1;
};
template <int N> struct T {
  static const int v = 1 << N; // expected-error {{in-class initializer for static data member is not a constant expression}}
};
T<31> t31;
T<32> t32; // expected-note {{in instantiation of}}
} // namespace static_members

namespace of_noexcept {
int x;
constexpr int one() { return 1; }
struct B {
  constexpr explicit operator bool() const { return true; }
};
enum E { e0, e1, e2 };
enum class Scoped { a };
void use();
void a() noexcept(2); // expected-error {{noexcept specifier argument evaluates to 2, which cannot be narrowed to type 'bool'}}
void b() noexcept(1.0); // expected-error {{conversion from 'double' to 'bool' is not allowed in a converted constant expression}}
void c() noexcept(&x); // expected-error {{conversion from 'int *' to 'bool' is not allowed in a converted constant expression}}
void d() noexcept(x); // expected-error {{noexcept specifier argument is not a constant expression}}
void e() noexcept(Scoped::a); // expected-error {{value of type 'of_noexcept::Scoped' is not implicitly convertible to 'bool'}}
void f() noexcept(use); // expected-error {{conversion from 'void ()' to 'bool' is not allowed in a converted constant expression}}
void valid() noexcept(1), valid() noexcept(e1), valid() noexcept(B()), valid() noexcept(one());
struct S {
  static int n();
  void a() noexcept(n()); // expected-error {{noexcept specifier argument is not a constant expression}}
  void b() noexcept(sizeof(S)) {}
  void c() noexcept(noexcept(d())), d() noexcept;
  friend void of_noexcept_e() noexcept(e2) {} // expected-error {{noexcept specifier argument evaluates to 2, which cannot be narrowed to type 'bool'}}
};
template <class T> void size(T) noexcept(sizeof(T)) {} // expected-error {{noexcept specifier argument evaluates to 4, which cannot be narrowed to type 'bool'}}
void use() {
  size('a');
  size(1); // expected-note {{in instantiation of}}
  auto l = []() noexcept(1.5) {}; // expected-error {{conversion from 'double' to 'bool' is not allowed in a converted constant expression}}
}
} // namespace of_noexcept

namespace of_explicit {
struct S {
  explicit(2) S(int); // expected-error {{explicit specifier argument evaluates to 2, which cannot be narrowed to type 'bool'}}
  explicit(1) S(char);
  explicit(nullptr) S(long); // expected-error {{conversion from 'std::nullptr_t' to 'bool' is not allowed in a converted constant expression}}
};
} // namespace of_explicit

namespace of_templates {
struct D {
  constexpr operator double() const { return 1; }
};
struct I {
  constexpr operator long() const { return 1; }
};
template <int> struct A {};
A<D{}> d; // expected-error {{' to 'int' is not allowed in a converted constant expression}}
A<I{}> i;
} // namespace of_templates

namespace narrowing {
double d;
int a{d}; // expected-error {{type 'double' cannot be narrowed to 'int' in initializer list}}
int b{1.5f}; // expected-error {{type 'float' cannot be narrowed to 'int' in initializer list}}
bool c{&d}; // expected-error {{type 'double *' cannot be narrowed to 'bool' in initializer list}}
unsigned e{-1}; // expected-error {{constant expression evaluates to -1 which cannot be narrowed to type 'unsigned int'}}
char f{300}; // expected-error {{constant expression evaluates to 300 which cannot be narrowed to type 'char'}}
char g{a}; // expected-error {{non-constant-expression cannot be narrowed from type 'int' to 'char' in initializer list}}
} // namespace narrowing

namespace folded_const_objects {
const double d[] = {1, 2};
const double x = 3.5;
struct A {
  int v;
};
const A ca = {4};
enum { e1 = int(d[1]), e2 = int(x), e3 = ca.v };
static_assert(e1 == 2 && e2 == 3 && e3 == 4);
int a1[int(d[1])];
int a2[int(x)];
int a3[ca.v];
static_assert(sizeof(a1) == 2 * sizeof(int) && sizeof(a2) == 3 * sizeof(int) && sizeof(a3) == 4 * sizeof(int));
struct S {
  int bf1 : int(d[1]);
  int bf2 : int(x);
  int bf3 : ca.v;
  int m[int(d[1])];
};
static_assert(sizeof(S::m) == 2 * sizeof(int));
void in_function() {
  static int sa[int(d[1])];
  int local[int(d[1])] = {};
  static_assert(sizeof(sa) == 2 * sizeof(int) && sizeof(local) == 2 * sizeof(int));
}
enum Fixed : int { ef = int(d[1]) }; // expected-error {{enumerator value is not a constant expression}}
static_assert(int(d[1]) == 2); // expected-error {{static assertion expression is not an integral constant expression}}
constexpr int cx = int(d[1]); // expected-error {{constexpr variable 'cx' must be initialized by a constant expression}}
template <int N> struct T {};
T<int(d[1])> t; // expected-error {{non-type template argument is not a constant expression}}
union U {
  int a;
  float b;
};
constexpr U u = {1};
enum { eu = int(u.b) }; // expected-error {{expression is not an integral constant expression}}
int runtime();
const double dyn[] = {1, double(runtime())};
enum { ed = int(dyn[0]) }; // expected-error {{expression is not an integral constant expression}}
const double d2 = 2;
auto new_inner = new int[3][int(d2)]; // expected-error {{array size is not a constant expression}}
auto new_paren = new (int[3][int(d2)]); // expected-error {{array size is not a constant expression}}
auto new_outer = new (int[int(d2)]);
template <class T> struct DepElem {
  T a[int(d2)]; // expected-error {{fields must have a constant size: 'variable length array in structure' extension will never be supported}}
};
template <class T> struct NonDepElem {
  int a[int(d2)];
};
NonDepElem<int> non_dep_elem;
void param_vla(int (&r)[int(d2)]);
void param_vla_named(int n, int (*r)[n]);
void param_vla_def(int n, int (&r)[n]) {}
auto param_vla_lambda = [](int n, int (*r)[n]) { return 0; };
enum class ScopedBound { a = 3 };
auto new_scoped_paren = new (int[ScopedBound::a]); // expected-error {{'folded_const_objects::ScopedBound'}}
auto new_scoped = new int[ScopedBound::a]; // expected-error {{'folded_const_objects::ScopedBound'}}
int arr_scoped[ScopedBound::a]; // expected-error {{'folded_const_objects::ScopedBound'}}
auto new_auto_paren = new (auto[2]); // expected-error {{cannot allocate array of 'auto'}}
auto new_auto = new auto[2]; // expected-error {{cannot allocate array of 'auto'}}
auto new_sizeof = new int[3][sizeof(int[int(d2)])]; // expected-error {{array size is not a constant expression}}
template <class T> T var_tmpl_vla[int(d2)]; // expected-error {{variable length array declaration not allowed at file scope}}
template <class T> void fn_static_vla() {
  static T v[int(d2)]; // expected-error {{static}}
}
template void fn_static_vla<int>();
template <class T> using AliasVla = T[int(d2)]; // expected-error {{variable length array declaration not allowed at file scope}}
AliasVla<int> alias_vla;
} // namespace folded_const_objects

// Folding knows these values, but the rules of constant expressions do not allow them.
namespace folded_only {
extern const int weak __attribute__((weak)) = 10;
static_assert(weak == 10); // expected-error {{static assertion expression is not an integral constant expression}}
constexpr int copy = weak; // expected-error {{constexpr variable 'copy' must be initialized by a constant expression}}
constexpr long self = (long)&self; // expected-error {{constexpr variable 'self' must be initialized by a constant expression}}
struct S {
  static const int overflow = 1000000 * 1000000; // expected-error {{in-class initializer for static data member is not a constant expression}}
};
} // namespace folded_only

// [class.static.data]/4: the initializer is a constant expression. That its value can be computed is not enough.
namespace folded_in_class {
const double floating = 7.5;
struct A {
  static const int from_literal = (int)7.5;
  static const int from_variable = (int)floating; // expected-error {{in-class initializer for static data member is not a constant expression}}
};
template <class T> struct B {
  static const T member = (T)floating; // expected-error {{in-class initializer for static data member is not a constant expression}}
};
int use = B<int>::member; // expected-note 0+{{}}
} // namespace folded_in_class
