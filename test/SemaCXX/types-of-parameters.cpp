// RUN: %S/Inputs/verify.py %s -fnew-frontend -std=c++20
// Types of value parameters that need no use of the template, and of members, constructors and ranges.
template <template <void> class> struct A1; // expected-error {{non-type template parameter has incomplete type 'void'}}
template <void[]> struct A2;                // expected-error {{array has incomplete element type 'void'}}
template <class T> struct A3 {
  template <T &> struct B; // expected-error {{cannot form a reference to 'void'}}
};
template struct A3<void>;
template struct A3<int>;
template <class T> struct A4 {
  template <T> void f(); // expected-error {{non-type template parameter has incomplete type 'void'}}
};
template struct A4<void>;
template <class T> struct A5 {
  template <T> friend class X1; // expected-error {{non-type template parameter has incomplete type 'void'}}
};
template struct A5<void>;

template <class T> struct D {
  mutable T x; // expected-error {{'mutable' and 'const' cannot be mixed}} expected-error {{'mutable' cannot be applied to references}}
};
D<int> d1;
D<const int *> d2;
template struct D<const int>;
template struct D<int &>;

struct F1 {
  F1();
};
const F1::F1() {} // expected-error {{constructor cannot have a return type}}
void f2() {
  int a[2] = {};
  for (struct S { S(int) {} } s : a) // expected-error {{types may not be defined in a for range declaration}}
    ;
}

// Of a list that the same declaration has nothing is known.
template <class T> struct G1 {
  template <T t> struct B {};
  template <T t> void f();
  template <class U, template <U> class P> void g(U, P<1>);
};
class G2 {
  template <class T> template <T t> friend struct G1<T>::B;
  template <class T> template <T t> friend void G1<T>::f();
};
template <class T> struct G3 {
  template <class U> template <U u> friend struct G1<U>::B;
};
template struct G1<int>;
template struct G3<void>;
