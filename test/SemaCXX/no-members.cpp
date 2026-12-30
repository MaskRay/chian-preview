// Types without members in front of "::"
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <class T> struct A {
  typename T::x a; // expected-error {{type 'char' cannot be used prior to '::' because it has no members}}
};
A<char> a;
template <class T> int f() {
  return T::z + sizeof(typename T::x); // expected-error {{type 'int *' cannot be used prior to '::' because it has no members}}
}
int i = f<int *>();
template <class T> void g() {
  typename T::type::x v; // expected-error {{type 'int[2]' cannot be used prior to '::' because it has no members}}
  T::h();
  T::template k<int>();
}
void h() {
  g<int[2]>();
}
template <class T> typename T::x first(T, typename T::y);
int first(...);
int l = first(1, 2);
template <class T, class U = typename T::x> struct D {}; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
D<int> d;
enum E { e };
template <class T> void en() { typename T::x a; } // expected-error {{no type named 'x' in 'E'}}
void m() { en<E>(); }
