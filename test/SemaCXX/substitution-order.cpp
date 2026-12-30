// CWG1227: arguments are substituted in the order of the text, up to the first that fails
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// expected-no-diagnostics
template <class T> struct trap { typedef typename T::none type; };
template <bool, class T = void> struct enable_if { typedef T type; };
template <class T> struct enable_if<false, T> {};
template <class T> typename enable_if<sizeof(T) == 17>::type f(const T &, typename trap<T>::type * = 0);
int f(...);
template <class T> auto g(T) -> typename enable_if<sizeof(T) == 17>::type;
int g(...);
template <class T, typename enable_if<sizeof(T) == 17>::type * = nullptr> typename trap<T>::type h(T);
int h(...);
template <class T> int k(typename enable_if<sizeof(T) == 17>::type *, typename trap<T>::type *);
template <class T> int k(...);
struct S {
  template <class T> typename enable_if<sizeof(T) == 17>::type m(T, typename trap<T>::type * = 0);
  int m(...);
  template <class T, class = typename enable_if<sizeof(T) == 17>::type> S(T, typename trap<T>::type * = 0);
  S();
};
int i = f('a') + g('a') + h('a') + k<char>(0, 0) + S().m('a');
