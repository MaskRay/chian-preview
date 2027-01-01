// RUN: %S/Inputs/verify.py %s -std=c++20
// Objects of abstract classes.
struct A {
  A(int);
  virtual ~A() = 0;
};
struct Derived : A {
  using A::A;
};
// Only the definition of a function may not have such a parameter or result ([class.abstract]/3).
void parameter(A);
A result();
void removed(A) = delete;
using Type = A(A);
void parameter(A) {} // expected-error {{parameter type 'A' is an abstract class}}
A result() { throw 1; } // expected-error {{return type 'A' is an abstract class}}
auto trailing() -> A { throw 1; } // expected-error {{return type 'A' is an abstract class}}
struct Members {
  Members(A) {} // expected-error {{parameter type 'A' is an abstract class}}
  friend void of_friend(A) {} // expected-error {{parameter type 'A' is an abstract class}}
  void declared(A);
};
auto lambda = [](A) {}; // expected-error {{parameter type 'A' is an abstract class}}
template <class T> struct Members2 {
  void f(T) {} // expected-error {{parameter type 'A' is an abstract class}}
};
Members2<A> not_used;
template struct Members2<A>; // expected-note {{}}

// Conversions by a constructor.
const A &global = 1; // expected-error {{allocating an object of abstract class type}}
const A &derived = Derived(1);
Derived inherited(1);
void reference(const A &);
void reference(...);
void call() { reference(1); } // expected-error {{allocating an object of abstract class type}}
void by_default(const A & = 1); // expected-error {{allocating an object of abstract class type}}
static_assert(!__is_convertible(int, const A &));
static_assert(!__is_constructible(const A &, int));
static_assert(!__is_constructible(A &&, int));
template <class T> concept Made = requires { static_cast<const T &>(1); };
static_assert(!Made<A> && Made<Derived>);
