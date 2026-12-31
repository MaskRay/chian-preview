// Enumerators, bounds and other constants with an error, and what uses them
// RUN: %S/Inputs/verify.py %s -std=c++20
int n;
enum A {
  a = n, // expected-error {{expression is not an integral constant expression}}
  b,
  c = b + 1,
  d = none, // expected-error {{use of undeclared identifier 'none'}}
  e
};
static_assert(b == 1 && c == 2 && e == 4);
enum B : unsigned char {
  f = 255,
  g, // expected-error {{enumerator value 256 is not representable in the underlying type 'unsigned char'}}
  h,
  i = 256, // expected-error {{enumerator value evaluates to 256, which cannot be narrowed to type 'unsigned char'}}
  j
};
int k = e + b + h + j;
struct S {
  enum {
    x = n, // expected-error {{expression is not an integral constant expression}}
    y
  };
  int m[y];
};
template <class T> struct U {
  enum {
    x = T::v, // expected-error {{no member named 'v' in 'S'}}
    y = n, // expected-error {{expression is not an integral constant expression}}
    z = sizeof(T)
  };
  int m[z];
};
U<S> u;
enum class C {
  p = 1.5, // expected-error {{conversion from 'double' to 'int' is not allowed in a converted constant expression}}
  q = "a", // expected-error {{value of type 'const char[2]' is not implicitly convertible to 'int'}}
  r
};
C v = C::r;
enum D {
  big = 0xffffffffffffffff,
  bigger
};
struct W {
  enum E2 : int {
    w = n // expected-error {{enumerator value is not a constant expression}}
  };
  static const int o = w;
};
int a1[n]; // expected-error {{variable length array declaration not allowed at file scope}}
typedef int a2[n]; // expected-error {{variable length array declaration not allowed at file scope}}
struct a3 {
  int m[n]; // expected-error {{fields must have a constant size: 'variable length array in structure' extension will never be supported}}
};
template <class T> struct F {
  static char f(T);
  static const bool value = sizeof(f<T>(none)) == 1; // expected-error {{use of undeclared identifier 'none'}}
  static const int w = sizeof(typename T::x); // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
int f1[F<int>::value ? 1 : -1];
int f2[F<int>::w];
static_assert(F<int>::w);
template <int> struct H {};
H<F<int>::w> h1;
enum I {
  i1 = F<int>::w,
  i2 = 3
};
static_assert(i2 == 3);
struct J {
  int j : F<int>::w;
};

// Arguments of templates that would change their value.
namespace arguments {
template <bool> struct Bool {};
template <unsigned char> struct Char {};
template <int> struct Int {};
void a(Bool<100>);        // expected-error {{non-type template argument evaluates to 100, which cannot be narrowed to type 'bool'}}
void b(Char<256>);        // expected-error {{non-type template argument evaluates to 256, which cannot be narrowed to type 'unsigned char'}}
void c(Char<-1>);         // expected-error {{non-type template argument evaluates to -1, which cannot be narrowed to type 'unsigned char'}}
void d(Int<4294967295u>); // expected-error {{non-type template argument evaluates to 4294967295, which cannot be narrowed to type 'int'}}
void e(Bool<true>);
} // namespace arguments
