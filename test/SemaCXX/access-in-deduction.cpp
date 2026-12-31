// Constructors name private members of their class, also when its arguments are deduced from them.
// RUN: %S/Inputs/verify.py %s -std=c++20
int two[2];
template <class T> class Private {
  using Type = T;
  static constexpr int size = 2;
  struct Nested {
    using Type = T;
  };

public:
  Private(Type);
  Private(Type, typename Nested::Type);
  template <class U> Private(Type, U (&)[size]) requires(size == 2);
  template <int N = size> Private(T, char *);
};
Private p1(1), p2(1, 2), p3(1, two), p5(1, (char *)nullptr);
Private p4 = 'a';
static_assert(__is_same(decltype(p4), Private<char>));
template <class T> void function() { Private p(T{}); }
template void function<int>();
template <class T> class Protected {
protected:
  using Type = T;
};
template <class T> class Derived : Protected<T> {
  using Type = typename Protected<T>::Type;

public:
  Derived(T, Type);
};
Derived d(1, 2);

template <class T> class PrivateConstructor {
  PrivateConstructor(T);
};
PrivateConstructor c(1); // expected-error {{calling a private constructor of class 'PrivateConstructor<int>'}}
template <class T> struct Other {
  Other(T, typename T::Type);
};
Other o(p1, 1); // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'Other'}}
