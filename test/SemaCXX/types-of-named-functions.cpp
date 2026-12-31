// RUN: %S/Inputs/verify.py %s -std=c++20
// What decltype(f) and constraints see of functions and members that nothing uses.
template <class T> constexpr bool is_noexcept = false;
template <class R, class... A> constexpr bool is_noexcept<R(A...) noexcept> = true;
template <class R, class... A> constexpr bool is_noexcept<R (*)(A...) noexcept> = true;
template <class R, class... A> constexpr bool is_noexcept<R(A..., ...) noexcept> = true;

// The operand of noexcept is only evaluated when something needs it.
int f1(int) noexcept(sizeof(int) > 1);
int f2(int) noexcept(sizeof(int) > 9);
int f3(...) noexcept(sizeof(int) > 1);
int f4(int) noexcept(sizeof(int) > 1);
template <class T> int f5(T) noexcept(sizeof(T) > 1);
struct S {
  static int f(int) noexcept(sizeof(S) > 1);
  static int deleted() = delete;
  int bits : 3;
  const int more_bits : 2 = 1;
  int whole;
};
static_assert(is_noexcept<decltype(f1)>);
static_assert(!is_noexcept<decltype(f2)>);
static_assert(is_noexcept<decltype(f3)>);
static_assert(is_noexcept<decltype(&f4)>);
static_assert(is_noexcept<decltype(f5<int>)>);
static_assert(!is_noexcept<decltype(f5<char>)>);
static_assert(is_noexcept<decltype(S::f)>);

template <class T> concept has_pointer_to_bits = requires { &T::bits; };
template <class T> concept has_pointer_to_more = requires { &T::more_bits; };
template <class T> concept has_pointer_to_whole = requires { &T::whole; };
static_assert(!has_pointer_to_bits<S> && !has_pointer_to_more<S> && has_pointer_to_whole<S>);
auto p = &S::bits; // expected-error {{address of bit-field requested}}

template <class T> using TypeOfDeleted = decltype(T::deleted);
template <class T> concept has_type_of_deleted = requires { typename TypeOfDeleted<T>; };
static_assert(!has_type_of_deleted<S>);
using T = decltype(S::deleted); // expected-error {{attempt to use a deleted function}}
