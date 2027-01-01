// Concepts in front of parameters, references to references, sizes of arrays, scopes of declarations
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: not lamvil -fno-clang -std=c++20 -DLAMVIL_ONLY -ferror-limit=0 -c %s -o /dev/null 2>&1 | FileCheck %s
int a;
int &&&r1 = a; // expected-error {{'r1' declared as a reference to a reference}}
int &(&r2)(int) = *(int &(*)(int))nullptr;
int &(r3) = a;
typedef int &Ref;
Ref(&r4) = a;
#ifdef LAMVIL_ONLY
// clang accepts references to references with parentheses between them.
// CHECK: :[[#@LINE+1]]:{{.*}} error: 'r5' declared as a reference to a reference
int &(&r5) = a;
// CHECK: :[[#@LINE+1]]:{{.*}} error: 'r6' declared as a reference to a reference
int &&(&r6) = a;
// CHECK: :[[#@LINE+1]]:{{.*}} error: type name declared as a reference to a reference
void f0(int &(&&));
// CHECK: :[[#@LINE+1]]:{{.*}} error: 'r' declared as a reference to a reference
template <class T> void f0(T &(&r));
#endif
void f1(int &&&); // expected-error {{type name declared as a reference to a reference}}
void f2(int &&&p); // expected-error {{'p' declared as a reference to a reference}}
using T1 = int &;
T1 &t1 = a;
T1 &&t2 = a;
template <class T> void f3(T &&x) {
  T &&y = x;
  T &&&z = x; // expected-error {{'z' declared as a reference to a reference}}
}
auto l1 = [](int &&&x) {}; // expected-error {{'x' declared as a reference to a reference}}
int &(&f4())[3]; // expected-error {{array of references of type 'int &'}}
int &(&f5)(); // expected-error {{declaration of reference variable 'f5' requires an initializer}}
int b = static_cast<int &&&>(a); // expected-error {{type name declared as a reference to a reference}}
template <class T, class U>
concept Two = true;
template <class T, class U = int>
concept OneOrTwo = true;
template <class T, class... U>
concept Pack = true;
template <class... T>
concept OnlyPack = true;
template <int N>
concept Value = true;
template <template <class> class X>
concept Template = true;
template <Two T> void g1(); // expected-error {{'Two' requires more than 1 template argument; provide the remaining arguments explicitly to use it here}}
template <Two<int> T> void g2();
template <OneOrTwo T> void g3();
template <Pack T> void g4();
template <OnlyPack T> void g5();
template <OnlyPack... T> void g6();
template <Value T> void g7(); // expected-error {{concept named in type constraint is not a type concept}}
template <Value<1> T> void g8(); // expected-error {{concept named in type constraint is not a type concept}}
template <Template T> void g9(); // expected-error {{concept named in type constraint is not a type concept}}
void g10(Two auto x); // expected-error {{'Two' requires more than 1 template argument; provide the remaining arguments explicitly to use it here}}
void g11(Value auto x); // expected-error {{concept named in type constraint is not a type concept}}
void g12(OneOrTwo auto x);
Two auto v1 = 1; // expected-error {{'Two' requires more than 1 template argument; provide the remaining arguments explicitly to use it here}}
Value auto v2 = 1; // expected-error {{concept named in type constraint is not a type concept}}
auto l2 = []<Two T>(T) {}; // expected-error {{'Two' requires more than 1 template argument; provide the remaining arguments explicitly to use it here}}
template <class T>
  requires requires(T t) {
    { t } -> Two; // expected-error {{'Two' requires more than 1 template argument; provide the remaining arguments explicitly to use it here}}
  }
void g13();
template <class T>
  requires requires(T t) {
    { t } -> Two<int>;
  }
void g14();
template <class T>
  requires requires(T t) {
    { t } -> Value; // expected-error {{concept named in type constraint is not a type concept}}
  }
void g15();
void arrays() {
  int x[-1], *y[-2], z[2][-3]; // expected-error {{'x' declared as an array with a negative size}}
  new int[2][-4]; // expected-error {{array}}
  (void)sizeof(int[-5]); // expected-error {{array size is negative}}
  typedef int t[-6]; // expected-error {{'t' declared as an array with a negative size}}
}
template <class T> struct Arrays {
  void f(int p[-4]) { // expected-error {{'p' declared as an array with a negative size}}
  }
};
struct Outer {
  template <class V> struct Inner;
  struct Plain;
  struct Whole {};
};
template <class V> struct Outer2 {
  struct Inner;
  template <class W> struct Inner2;
};
namespace N {
struct S;
template <class T> struct T1;
} // namespace N
struct Outer::Plain; // expected-error {{forward declaration of struct cannot have a nested name specifier}}
struct Outer::Whole; // expected-error {{forward declaration of struct cannot have a nested name specifier}}
struct Outer::Nope; // expected-error {{forward declaration of struct cannot have a nested name specifier}} // expected-error {{no struct named 'Nope' in 'Outer'}}
struct N::S; // expected-error {{forward declaration of struct cannot have a nested name specifier}}
union N::S; // expected-error {{forward declaration of union cannot have a nested name specifier}} // expected-error {{use of 'S' with tag type that does not match previous declaration}}
class ::Outer; // expected-error {{forward declaration of class cannot have a nested name specifier}}
template <> struct Outer::Inner<int>;
template <class V> struct Outer::Inner; // expected-error {{forward declaration of struct cannot have a nested name specifier}}
template <class V> struct Outer::Inner<V *>;
template <class V> struct Outer2<V>::Inner; // expected-error {{forward declaration of struct cannot have a nested name specifier}}
template <class V> template <class W> struct Outer2<V>::Inner2; // expected-error {{forward declaration of struct cannot have a nested name specifier}}
template <> struct Outer2<int>::Inner;
template <class T> struct N::T1; // expected-error {{forward declaration of struct cannot have a nested name specifier}}
template struct Outer2<char>::Inner; // expected-error {{explicit instantiation of undefined}}
struct N::S {};
struct Outer::Plain *pointer;
template <class T> void switches(T t, int i) {
  switch (i) {
  case 1:
  case 1:; // expected-error {{duplicate case value '1'}}
  }
  switch (i) {
  case 1:
  case 1:
  case sizeof(T):;
  }
  switch (t) {
  case 2:
  case 2:;
  }
  switch (sizeof(T)) {
  case 3:
  case 3:;
  }
}
namespace dependent_switch {
enum class E { A };
struct ToE { constexpr operator E() const { return E::A; } };
struct ToBoth {
  constexpr operator int() const { return 1; }
  constexpr operator long() const { return 2; }
};
struct ToDouble {
  constexpr operator double() const { return 1.0; }
};
struct ToWide {
  constexpr operator long long() const { return 0x100000000LL; }
};
struct ExplInt {
  constexpr explicit operator int() const { return 1; }
};
template <class T> void wide(T t) {
  switch (t) {
  case 0x100000000ULL: // expected-error {{cannot be narrowed to type 'int'}}
  case 0x80000000u: // expected-error {{cannot be narrowed to type 'int'}}
    break;
  }
}
template <class T> void conv(T t) {
  switch (t) {
  case ToE{}:
  case ToBoth{}:
    break;
  }
}
void conv_known(int i, long l, unsigned u, E e) {
  switch (e) { case ToE{}: break; }
  switch (l) { case ToBoth{}: break; }
  switch (i) { case ToBoth{}: break; }
  switch (u) { case ToBoth{}: break; } // expected-error {{ambiguous}}
  switch (i) { case ToDouble{}: break; } // expected-error {{not allowed in a converted constant expression}}
  switch (i) { case ToWide{}: break; } // expected-error {{cannot be narrowed to type 'int'}}
  switch (i) { case ExplInt{}: break; } // expected-error {{}}
}
void inst() {
  wide(0ULL);
  wide(0); // expected-note {{in instantiation}}
}
} // namespace dependent_switch
namespace M {
void known();
template <class T> void tknown(T);
} // namespace M
struct Friends {
  friend void ::nothing1(); // expected-error {{friend declaration of 'nothing1' does not match any declaration in the global namespace}}
  friend void M::nothing2(); // expected-error {{friend declaration of 'nothing2' does not match any declaration in namespace 'M'}}
  friend void M::known();
  friend void Outer::nothing3(); // expected-error {{friend declaration of 'nothing3' does not match any declaration in 'Outer'}}
  template <class T> friend void ::nothing4(T); // expected-error {{friend declaration of 'nothing4' does not match any declaration in the global namespace}}
  template <class T> friend void M::nothing5(T); // expected-error {{friend declaration of 'nothing5' does not match any declaration in namespace 'M'}}
  template <class T> friend void M::tknown(T);
};
