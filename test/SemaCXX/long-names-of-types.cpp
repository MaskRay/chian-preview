// The name of a type can be exponentially longer than its declaration. Failures that nobody sees do not print it.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class A, class B> struct P {
  int m;
};
template <int N> struct Deep {
  using T = typename Deep<N - 1>::T;
  using type = P<typename Deep<N - 1>::type, typename Deep<N - 1>::type>;
};
template <> struct Deep<0> {
  using T = int;
  using type = int;
};
using D = Deep<60>::type;
template <class T> T &&declval();
template <class...> using Void = void;
template <class T, class = void> constexpr bool can_add = false;
template <class T> constexpr bool can_add<T, Void<decltype(declval<T>() + 1)>> = true;
template <class T, class = void> constexpr bool can_call = false;
template <class T> constexpr bool can_call<T, Void<decltype(declval<T>()(1))>> = true;
template <class T, class = void> constexpr bool has_type = false;
template <class T> constexpr bool has_type<T, Void<typename T::type>> = true;
template <class T> concept HasNone = requires(T t) { t.none; };
void take(int *);
template <class T> concept Takes = requires(T t) { take(t); };
static_assert(!can_add<D> && !can_call<D> && !has_type<D> && !HasNone<D> && !Takes<D>);
static_assert(!__is_constructible(D &, const D &) && !__is_convertible(D, int) && !__is_assignable(D &, int));
int i = Deep<12>::type().none; // expected-error {{no member named 'none' in 'P<}}

// Each level is read and looked up once, not once for each way to read it.
template <class T> struct Of;
#define OF(x) Of<void(Of<void(Of<void(Of<void(x)>)>)>)>
OF(OF(OF(OF(OF(OF(OF(int))))))) * functions;
#define SIZE(x) sizeof(decltype(sizeof(decltype(sizeof(decltype(sizeof(decltype(x))))))))
static_assert(SIZE(SIZE(SIZE(SIZE(SIZE(SIZE(SIZE(SIZE('a')))))))) == sizeof(sizeof(int)));
template <int N> struct V {
  static constexpr int v = N;
};
#define VALUE(x) V<V<V<V<x>::v>::v>::v>::v
template <int N> constexpr int value() { return VALUE(VALUE(VALUE(VALUE(VALUE(VALUE(VALUE(VALUE(N)))))))); }
static_assert(value<7>() == 7);
template <class T> struct Id {
  using type = T;
};
#define TYPE(x) typename Id<typename Id<typename Id<typename Id<x>::type>::type>::type>::type
template <class T> TYPE(TYPE(TYPE(TYPE(TYPE(TYPE(TYPE(TYPE(T)))))))) same(T);
static_assert(__is_same(decltype(same(1L)), long));
#define CAST(x) (decltype((decltype((decltype((decltype(x))1))1))1))1
int casts = CAST(CAST(CAST(CAST(CAST(CAST(CAST(CAST(1))))))));
