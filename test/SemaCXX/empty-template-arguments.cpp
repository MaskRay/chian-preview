// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
// A partial specialization with a parameter that is a template: the kinds of its parameters count without arguments, too.
template <class...> struct Types {};
template <int...> struct Numbers {};
template <auto...> struct Values {};
template <class T, T...> struct Sequence {};
template <template <class...> class...> struct Templates {};

template <class T> constexpr int types = 0;
template <template <class...> class C, class... T> constexpr int types<C<T...>> = 1;
static_assert(types<Types<>> && types<Types<int, char>>);
static_assert(!types<Numbers<>> && !types<Values<>> && !types<Sequence<int>> && !types<Templates<>>);

template <class T> constexpr int numbers = 0;
template <template <int...> class C, int... N> constexpr int numbers<C<N...>> = 1;
static_assert(numbers<Numbers<>> && numbers<Numbers<1>> && numbers<Values<>>);
static_assert(!numbers<Types<>> && !numbers<Templates<>>);

template <class T> struct Kind {
  static constexpr int value = 0;
};
template <template <class...> class C, class... T> struct Kind<C<T...>> {
  static constexpr int value = 1;
};
template <template <int...> class C, int... N> struct Kind<C<N...>> {
  static constexpr int value = 2;
};
static_assert(Kind<Types<>>::value == 1 && Kind<Numbers<>>::value == 2);
