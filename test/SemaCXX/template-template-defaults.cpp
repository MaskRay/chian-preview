// The default arguments of a template template parameter are its own, not those of the template it stands for
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// expected-no-diagnostics
template <class A, class B> constexpr bool same = false;
template <class A> constexpr bool same<A, A> = true;
template <class Z, template <class T, class U = T *, class V = U const> class TT> struct Own {
  typedef TT<Z> type;
  template <class W> using one = TT<W, Z>;
  TT<char> member;
};
template <class T, class = int, class = float> struct Y3 {};
static_assert(same<Own<int, Y3>::type, Y3<int, int *, int *const>>);
static_assert(same<Own<int, Y3>::one<char>, Y3<char, int, const int>>);
static_assert(same<decltype(Own<int, Y3>::member), Y3<char, char *, char *const>>);
template <int I, template <class T, T v = I, T w = v + 1> class TT> struct Val { using type = TT<long>; };
template <class T, T a, T b = 100> struct V3 { static constexpr T sum = a + b; };
static_assert(Val<4, V3>::type::sum == 9);
template <class... T> struct Pack { static constexpr int n = sizeof...(T); };
static_assert(Own<int, Pack>::type::n == 3);
template <template <class T, class = T> class TT> int f(TT<int> *) { return 1; }
template <template <class T, class U = long, int = 3> class TT, class X> int g(TT<X> *) { return 1; }
template <class T, class U> struct Y2 {};
template <class T, class U, int> struct Y4 {};
int i = f((Y2<int, int> *)nullptr) + g((Y4<int, long, 3> *)nullptr);
template <template <class T, class = T> class TT> TT<int> h();
template <template <class T, class = T> class... TT> int packs(TT<int>... a);
int j = sizeof(h<Y2>()) + packs(Y2<int, int>());
template <template <class T, template <class> class C = Pack> class TT> struct In { TT<int> m; };
template <class T, template <class> class C> struct HasC { static constexpr int n = C<T>::n; };
static_assert(decltype(In<HasC>::m)::n == 1);
template <class T, class U> void none(T, U);
struct W { template <template <class T, class = T> class TT> static int s(TT<int>); };
int k = W::s(Y2<int, int>());
