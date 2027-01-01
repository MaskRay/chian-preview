// RUN: %S/Inputs/verify.py %s -std=c++20
// Friends that are members of class templates.
template <class T> struct A {
  void f();
  struct B {
    void g();
    template <class U> struct C {
      void h();
    };
  };
  template <class U> void m(U);
};
struct N {
  template <class U> struct D {
    void i();
  };
};
class X1 {
  template <class T> friend void A<T>::f();
};
class X2 {
  template <class T> friend void A<T>::B::g(); // expected-error {{'A<T>::B' does not name a class template}}
};
class X3 {
  template <class T> template <class U> friend void A<T>::B::template C<U>::h(); // expected-error {{template parameter of friend declaration cannot be deduced from 'A<T>::B::template C<U>}}
};
class X4 {
  template <class T> friend void N::D<T>::i();
};
class X5 {
  template <class T> template <class U> friend void A<T>::m(U);
};
class X6 {
  template <class T> friend void A<T *>::f();
};
class X7 {
  template <class T> friend struct A<T>::B;
};
class X8 {
  template <class T> friend class A;
};
class X9 {
  template <class T> friend void T::f(); // expected-error {{friend declaration does not name a member of a class template specialization}}
};
class Xa {
  template <class T, class U> friend void A<T>::f(); // expected-error {{template parameter of friend declaration cannot be deduced from 'A<T>}}
};
class Xb {
};
struct M {
  template <class T> struct O {
    template <class U> struct I {
      void f();
      int d;
    };
  };
};
class Xc {
  int v;
};
class Xd {
  template <class T> friend int A<T>::B::*pick(T);
};
auto lambda = [] {};
auto generic = []<class T> {};
class OfLambdas {
  friend decltype(lambda);
  friend constexpr auto decltype(lambda)::operator()() const; // expected-error {{a member of a lambda should not be the target of a friend declaration}}
  template <class T> friend constexpr auto decltype(generic)::operator()() const; // expected-error {{a member of a lambda should not be the target of a friend declaration}}
};

// A friend declaration names a function itself, not a using-declaration of it.
namespace friends_through_using {
struct A {
  void f();
};
struct B : A {
  using A::f;
  void f(int);
};
namespace n {
void g();
template <class T> void t(T);
} // namespace n
namespace m {
using n::g;
using n::t;
} // namespace m
struct C {
  friend void A::f();
  friend void B::f(int);
  friend void B::f(); // expected-error {{cannot befriend target of using declaration}}
  friend void n::g();
  friend void m::g(); // expected-error {{cannot befriend target of using declaration}}
  template <class T> friend void n::t(T);
  template <class T> friend void m::t(T); // expected-error {{cannot befriend target of using declaration}}
};
} // namespace friends_through_using

// A friend function template of the same name can be this one in a specialization, although another expression declares
// it, as in range-v3's any.
namespace friend_with_another_expression {
template <class T> constexpr bool yes = true;
template <bool, class T> struct If {};
template <class T> struct If<true, T> { using type = T; };
class Any {
  template <class T> friend typename If<(bool)yes<T>, T>::type cast(Any &);
  int held = 1;
};
template <class T> typename If<yes<T>, T>::type cast(Any &a) { return a.held; }
template <class T> T other(Any &a) { return a.held; } // expected-error {{'held' is a private member of}}
}
