// Aliases that ignore arguments, and arguments that make no type.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);

namespace detect {
template <class...> using void_t = void;
template <class D, class V, template <class...> class Op, class... A> struct detector {
  using type = D;
};
template <class D, template <class...> class Op, class... A> struct detector<D, void_t<Op<A...>>, Op, A...> {
  using type = Op<A...>;
};
template <class D, template <class...> class Op, class... A> using detected_or = detector<D, void, Op, A...>;
template <class D, template <class...> class Op, class... A>
using detected_or_t = typename detected_or<D, Op, A...>::type;
template <class T> using ptr = typename T::pointer;
struct P {
  using pointer = int *;
};
int run() {
  detected_or_t<char, ptr, P> p = nullptr;
  detected_or_t<char, ptr, int> c = 'c';
  return sizeof(c) - 1;
}
} // namespace detect

namespace partial {
template <class...> using void_t = void;
template <class T> struct RR {
  using type = T;
};
template <class T, class D> class U {
  template <class A, class B, class = void> struct Ptr {
    using type = A *;
  };
  template <class A, class B> struct Ptr<A, B, void_t<typename RR<B>::type::pointer>> {
    using type = typename RR<B>::type::pointer;
  };

public:
  using pointer = typename Ptr<T, D>::type;
};
struct D {
  using pointer = char *;
};
int run() {
  U<int, D>::pointer p = (char *)0;
  U<int, int>::pointer q = (int *)0;
  return 0;
}
} // namespace partial

namespace ignored {
template <class...> using void_t = void;
template <class T> struct RR {
  using type = T;
};
template <class A, class = void> struct P1 {
  static const int v = 0;
};
template <class A> struct P1<A, void_t<typename A::pointer>> {
  static const int v = 1;
};
template <class A, class = void> struct P2 {
  static const int v = 0;
};
template <class A> struct P2<A, void_t<typename RR<A>::type::pointer>> {
  static const int v = 1;
};
template <class A, class = void> struct P3 {
  static const int v = 0;
};
template <class A> struct P3<A, void_t<typename RR<A>::type>> {
  static const int v = 1;
};
static_assert(P1<int>::v == 0);
static_assert(P3<int>::v == 1);
static_assert(P2<int>::v == 0);
int run() { return 0; }
} // namespace ignored

namespace named {
template <class...> using void_t = void;
template <class... T> struct mk {
  using type = void;
};
template <class... T> using void_u = typename mk<T...>::type;
template <class A, class = void> struct P1 {
  static const int v = 0;
};
template <class A> struct P1<A, void_t<typename A::pointer>> {
  static const int v = 1;
};
template <class A, class = void> struct P4 {
  static const int v = 0;
};
template <class A> struct P4<A, void_u<typename A::pointer>> {
  static const int v = 1;
};
static_assert(P4<int>::v == 0);
static_assert(P1<int>::v == 0);
} // namespace named

namespace partial_order {
template <class T, class U> struct ct {
  typedef T type;
};
template <class...> struct pk {};
template <class...> using vt = void;
template <class, class, class = void> struct F;
template <class C, class... R> struct F<C, pk<R...>, vt<typename C::type>> {
  static const int n = 1;
};
template <class C, class R> struct F<C, R, void> {
  static const int n = 2;
};
int run() { return F<ct<int, int>, pk<int>>::n - 1 + F<int, pk<int>>::n - 2; }
} // namespace partial_order

namespace conditions {
template <bool, class T = void> struct enable_if {};
template <class T> struct enable_if<true, T> {
  typedef T type;
};
template <bool B, class T = void> using enable_if_t = typename enable_if<B, T>::type;
template <class T> constexpr bool u = true;
template <class T> constexpr bool w = sizeof(T) < 99;
template <class T> struct Opt {};
template <class T> inline enable_if_t<u<T> && w<T>> swap(Opt<T> &, Opt<T> &) {}
int run() {
  Opt<int> a, b;
  swap(a, b);
  return 0;
}
} // namespace conditions

namespace defaults {
template <class R, class T, class... A> struct isc {
  typedef R type;
};
struct any {
  template <class T, class... A> using ct = typename isc<bool, T, A...>::type;
  template <class T, class... A, ct<T, A...> = true> void emplace(A &&...) {}
  template <class T, class U, class... A, ct<T, U &, A...> = true> void emplace2(U, A &&...) {}
  template <class T, class V = T, ct<V, T> = true> any(T &&) {}
};
int run() {
  any a(1);
  a.emplace<int>(1, 2);
  a.emplace<int>();
  a.emplace2<int>(3, 4);
  return 0;
}
} // namespace defaults

namespace instances {
template <bool, class T> struct eif {};
template <class T> struct eif<true, T> {
  typedef T type;
};
template <class A> struct C {
  template <class U> static constexpr bool c() { return __is_constructible(A, const U &); }
};
struct NC {
  NC();
  NC(const NC &) = delete;
};
template <class A> struct Q {
  using P = C<A>;
  Q() {}
  template <class U1 = A, typename eif<P::template c<U1>(), bool>::type = true> Q(const A &) {}
};
Q<NC> a;
int f(long i) {
  Q<long> q(i);
  return 0;
}
template <class A> struct R {
  using P = C<A>;
  R() {}
  template <class U1 = A> R(const A &, typename eif<P::template c<U1>(), bool>::type = true) {}
};
R<NC> b;
int g(long i) {
  R<long> q(i);
  return 0;
}
int run() { return f(1) + g(1); }
} // namespace instances

namespace unevaluated {
template <class T> struct ident {
  using type = T;
};
template <class R, class Ret> struct impl {
  using Res = typename R::type;
  static Res get() noexcept;
  template <class T> static void conv(typename ident<T>::type) noexcept;
  template <class T, bool N = noexcept(conv<T>(get())), typename = decltype(conv<T>(get())),
            bool D = __reference_converts_from_temporary(T, Res)>
  static ident<int> test(int);
  template <class T, bool N = false> static ident<char> test(...);
  using type = decltype(test<Ret, true>(1));
};
int run() {
  return sizeof(typename impl<ident<int>, int>::type::type) - 4 + sizeof(typename impl<ident<int *>, int>::type::type) -
         1;
}
struct A {
  A(int);
};
struct B1 {};
struct D1 : B1 {};
static_assert(__reference_converts_from_temporary(const A &, int));
static_assert(!__reference_converts_from_temporary(const B1 &, D1 &));
static_assert(__reference_converts_from_temporary(const long &, int));
static_assert(!__reference_converts_from_temporary(int &&, int &&));
static_assert(!__reference_converts_from_temporary(int, long));
} // namespace unevaluated

// A redeclaration can name the alias itself, which stands for the same type.
namespace redeclared {
template <int N> using A = long;
template <int N> using A = A<N>;
template <int N> using A = A<N + 1>;
static_assert(__is_same(A<1>, long));
} // namespace redeclared

int main() {
  printf("detect %d\n", detect::run());
  printf("partial %d\n", partial::run());
  printf("ignored %d\n", ignored::run());
  printf("partial_order %d\n", partial_order::run());
  printf("conditions %d\n", conditions::run());
  printf("defaults %d\n", defaults::run());
  printf("instances %d\n", instances::run());
  printf("unevaluated %d\n", unevaluated::run());
}
