// RUN: lamvil++ -std=c++20 -w -fno-clang -fnew-frontend -c %s -o %t.o
// What the headers of libstdc++ and LLVM need from the front end that makes instances from trees.

// A using-declaration in a template names a template; what it names does not depend on the call.
namespace n {
template <class T> struct Traits { static const int digits = sizeof(T) * 8; };
template <class T> using Alias = Traits<T>;
} // namespace n
template <class T> constexpr int width(T) {
  using n::Alias;
  if constexpr (Alias<T>::digits < Alias<long>::digits)
    return Alias<long>::digits;
  else
    return Alias<T>::digits + 1;
}
static_assert(width('a') == 64 && width(1L) == 65);

// A nested requirement is any expression.
template <class T> constexpr bool is_small = requires { requires !requires(T x) { x.big(); } && sizeof(T) < 8; };
struct Big { void big(); };
static_assert(is_small<int> && !is_small<Big> && !is_small<long>);

// The default argument is in the second of three declarations.
template <class C> struct Chars {};
template <class C, class T> class It;
template <class C, class T = Chars<C>> class It;
template <class D> int copy(It<D> *);
template <class C, class T> class It {};
static_assert(__is_same(It<char>, It<char, Chars<char>>));

// The alignment of a class needs its parameters.
template <class T> struct alignas(T) Empty {};
template <class T, unsigned N> struct Storage { alignas(T) char x[N * sizeof(T)]; };
template <class T> struct alignas(T) Storage<T, 0> {};
static_assert(alignof(Storage<long, 0>) == 8 && alignof(Empty<short>) == 2);

// The type of a conversion function is a name of the class around, not of the base.
template <class T> struct Base { operator T() const; };
struct Atomic : Base<short> {
  typedef short type;
  typedef Base<short> base;
  using base::operator type;
};

// A declaration in an instance needs a function of it.
template <bool B> struct Bool { static constexpr bool value = B; };
template <bool, class T> struct Enable {};
template <class T> struct Enable<true, T> { using type = T; };
template <class A> struct One {
  template <class X> static constexpr bool same() { return Bool<__is_assignable(A &, X)>::value; }
  One &operator=(typename Enable<same<const A &>(), const One &>::type);
};
static_assert(sizeof(One<int>) == 1);

// Friends with one name of several classes.
template <class I> struct A { friend constexpr int code(const A<I> &) { return 1; } };
struct B { friend constexpr int code(const B &) { return 2; } };
template <class I> struct C { friend constexpr int code(const C<I> &) { return 3; } };
static_assert(code(A<int>()) == 1 && code(B()) == 2 && code(C<int>()) == 3);

// The constraint of an assignment operator needs a function of the class before the class is complete.
template <class T> struct Pair {
  T a;
  template <class U> static constexpr bool assignable() { return __is_assignable(T &, U); }
  Pair &operator=(const Pair &) requires(assignable<const T &>()) = default;
  Pair &operator=(const Pair &) = delete;
};
static_assert(__is_assignable(Pair<int> &, const Pair<int> &));
static_assert(!__is_assignable(Pair<const int> &, const Pair<const int> &));

// _Atomic of a parameter in a type.
template <class T> struct identity {
  typedef T type;
};
template <class T> void take_atomic(identity<_Atomic T>, identity<const _Atomic(T *)>) {}
void use_atomic(identity<_Atomic int> a, identity<const _Atomic(int *)> b) { take_atomic<int>(a, b); }

// The friend is the class of the block, and a member of a local class can be defined behind it.
void local() {
  class Outer {
    class First;
    class Second;
  };
  class Outer::First {
    friend class Second;
    typedef int I;
  };
  class Outer::Second {
    First::I x;
  };
}

// The object of the inner class is the one whose members get their initializers.
struct Inner { int a = 3; int b = a + 1; };
struct Around { int a = 7; int f() { return [&] { return Inner{a}.b; }(); } };

// Constraints of assignment operators call functions of the complete class.
#include <filesystem>
#include <future>
