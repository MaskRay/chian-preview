// RUN: %S/Inputs/verify.py %s -std=c++20
// What the type of a function cannot be.
typedef __SIZE_TYPE__ size_t;

namespace trailing {
template <class T> concept Any = true;
auto f() -> int;
int g() -> int;       // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
const auto h() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'const auto'}}
Any auto i() -> int;  // expected-error {{function with trailing return type must specify return type 'auto', not}}
using T = auto() -> int;
using U = void() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'void'}}
struct A {
  auto f() const -> int;
  auto *g() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'auto}}
};
} // namespace trailing

namespace of_typedefs {
typedef int F() const;
F f; // expected-error {{non-member function}}
struct A {
  F g;
  static F h;  // expected-error {{static member function}}
  friend F f2; // expected-error {{non-member function}}
};
} // namespace of_typedefs

namespace exceptions {
void known() noexcept;
struct A {
  friend void known() noexcept(true);
  friend void known() noexcept(false); // expected-error {{exception specification in declaration does not match previous declaration}}
};
template <class T> struct B {
  void f() noexcept(T::a);
  void g() noexcept(T::a);
};
template <class T> void B<T>::f() noexcept(T::a) {}
template <class T> void B<T>::g() noexcept(T::b) {} // expected-error {{exception specification in declaration does not match previous declaration}}
} // namespace exceptions

namespace defaulted {
struct D {
  D();
  // Errors before C++20.
  D(volatile D &) = default;
  D &operator=(const D &&) = default;
};
struct B {
  template <class> B(const B &) = default; // expected-error {{may be defaulted}}
};
void use(D &a) {
  D b = a; // expected-error {{deleted}}
  a = static_cast<const D &&>(a); // expected-error {{deleted}}
}
} // namespace defaulted

struct Members {
  template <class T> static void *operator new(T); // expected-error {{'operator new' template must have at least two parameters}}
  template <class T> void operator delete(void *, T);
  void explicit_object(this Members);  // expected-error {{explicit object parameters are incompatible with C++ standards before C++2b}}
};
void operator delete(void *, Members);
void operator delete(void *, Members) noexcept;
void operator delete(void *, Members) noexcept(false); // expected-error {{exception specification in declaration does not match previous declaration}}
void *operator new(size_t) noexcept; // expected-error {{exception specification in declaration does not match previous declaration}}
