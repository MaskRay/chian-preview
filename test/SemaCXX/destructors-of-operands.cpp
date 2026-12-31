// RUN: %S/Inputs/verify.py %s -std=c++20
// Deleted destructors in operands that are not evaluated
template<class T> struct A { ~A() = delete; int m; };
template<class T> auto h() -> A<T>;
template<class T> auto i(T) -> T;
int j(const A<int> &);
using T1 = decltype(h<int>());
using T2 = decltype((h<int>()));
using T3 = decltype(i(h<int>())); // expected-error {{attempt to use a deleted function}}
using T4 = decltype(j(h<int>())); // expected-error {{attempt to use a deleted function}}
using T5 = decltype(0, h<int>());
using T6 = decltype(h<int>(), 0); // expected-error {{attempt to use a deleted function}}
using T7 = decltype(h<int>().m); // expected-error {{attempt to use a deleted function}}
int s = sizeof(h<int>()); // expected-error {{attempt to use a deleted function}}
int n = noexcept(h<int>()); // expected-error {{attempt to use a deleted function}}
using Ta = decltype(static_cast<const A<int>&>(h<int>())); // expected-error {{attempt to use a deleted function}}
using Tb = decltype(new A<int>);
using Tc = decltype(true ? h<int>() : h<int>()); // expected-error {{attempt to use a deleted function}}

// A reference bound to a temporary by a default member initializer is an error only where the constructor is defined.
namespace short_lived_references {
struct Text {
  Text(const char *);
};
struct Quiet {
  Quiet(const char *) noexcept;
};
struct Throwing {
  const Text &text = "x";
};
struct Silent {
  const Quiet &quiet = "x";
  int own = 1, &number = own;
};
static_assert(__is_constructible(Throwing) && !__is_nothrow_constructible(Throwing));
static_assert(__is_constructible(Silent) && __is_nothrow_constructible(Silent));
} // namespace short_lived_references

// The destructors of temporaries and of arguments can throw, too.
namespace throwing_destructors {
struct Loud {
  Loud(int = 0) noexcept;
  ~Loud() noexcept(false);
  int i;
};
void byValue(Loud) noexcept;
void byReference(const Loud &) noexcept;
static_assert(!noexcept(byValue(1)) && !noexcept(byReference(1)));
void function() { static_assert(!noexcept((Loud[2]){})); }
struct FromMember {
  int i = Loud(1).i;
};
struct FromCall {
  int i = (byValue(1), 2);
};
struct FromOperand {
  int i = sizeof(Loud(1));
};
static_assert(!__is_nothrow_constructible(FromMember) && !__is_nothrow_constructible(FromCall));
static_assert(__is_nothrow_constructible(FromOperand));
} // namespace throwing_destructors
