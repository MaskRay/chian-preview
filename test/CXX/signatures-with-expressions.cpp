// Symbols and __PRETTY_FUNCTION__ of functions whose types have expressions or aliases that ignore their arguments.
// RUN: env LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t
extern "C" int puts(const char *);
#define SHOW { puts(__PRETTY_FUNCTION__); return {}; }

template <bool, class T> struct If { typedef T type; };
template <bool B, class T> using IfT = typename If<B, T>::type;
template <class...> using Void = void;
template <class T, class> using First = T;
template <int> using Int = int;
template <int> using Array = int[3];
template <class T> constexpr int value = 1;

template <class T> IfT<sizeof(T) == 4, int> f1() SHOW
template <class T> typename If<(sizeof(T) > 2), int>::type f2(T (&)[sizeof(T) + 1]) SHOW
template <class T> auto f3(T a) -> decltype(a + 1) SHOW
template <class T, int N> If<(N > 1), T> f4() SHOW
template <class T, IfT<(sizeof(T) > 2), int> * = nullptr>
const If<sizeof(T *) == 8, T> *f5(If<sizeof(T *) == 8, T> &&, const T (*)[sizeof(T)]) SHOW
template <class... T> IfT<sizeof...(T) == 2, int> f6(T...) SHOW
template <class T> struct S {
  template <int N> static Int<N + sizeof(T)> f7(If<(N > 1), T> *) SHOW
  typedef int type;
};

template <class T> Int<value<T>> g1() SHOW
template <class T> First<int, typename T::type> g2(T) SHOW
template <class T> First<T *, typename T::type> g3(T) { return {}; }
template <class T> int g4(Array<value<T>> &) SHOW
template <class T> const First<int, T> *g5(First<int *, T>, First<int *, T>) SHOW
template <class T> Void<T, decltype(T() + 1)> g6() { puts(__PRETTY_FUNCTION__); }
template <class T> Void<typename T::type> *g7() SHOW

int main() {
  int a[5], b[4], c[3];
  f1<int>(), f2(a), f3(1), f4<int, 3>(), f5<int>({}, &b), f6(1, 2), S<int>::f7<3>(nullptr);
  g1<int>(), g2(S<int>()), g3(S<int>()), g4<int>(c), g5<int>(a, a), g6<int>(), g7<S<int>>();
}
