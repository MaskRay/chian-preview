// Names of functions whose parameters name a template parameter that is a template.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
template <class...> struct Many {};
template <class, class...> struct First {};
template <int...> struct Ints {};
template <int> struct Int {};
template <class T, T... V> struct Values {};
template <class T>
concept C = true;
template <C> struct Constrained {};
template <template <class> class> struct Outer {};
// The arguments for a pack are one.
template <template <class...> class TT> void one(TT<int>, TT<>) {}
template <template <class...> class TT, class T> void nested(TT<T> *, TT<TT<T>, T> *, TT<T> *) {}
template <template <class, class...> class TT, class... T> void behind(TT<int>, TT<int, T...>) {}
template <template <int...> class TT, int N> void values(TT<1, 2>, TT<N>) {}
template <template <class...> class TT> auto result() -> decltype(TT<int>()) { return {}; }
template <template <class...> class TT> struct Member {
  template <template <class...> class UU> void f(TT<int>, UU<int>) {}
};
// It is not known which argument is the first one.
template <template <class, class...> class TT, class... T> void unknown(TT<T...>) {}
// The declaration of the parameter is written if that of the argument is different.
template <template <class> class TT> void single(TT<int>) {}
template <template <C> class TT> void constrained(TT<int>) {}
template <template <class T, T> class TT> void own_type(TT<int, 1>) {}
template <class T, template <T> class TT> void outer_type(TT<1>) {}
template <template <template <class> class> class TT> void lists(TT<Constrained> *) {}
template <template <class...> class... TT> void packs(TT<int>...) {}
// The values have the types of the parameters of TT.
template <class, unsigned long> struct Sized {};
template <class, long...> struct Longs {};
template <template <class, unsigned long> class TT> void converted(TT<int, 3>) {}
template <template <class, unsigned long> class TT, class T> TT<T, 1> converted_result(T) { return {}; }
template <template <class, long...> class TT> void converted_pack(TT<int, 1, true>) {}
template <class... T> struct Fixed {
  template <T... N> void values() {}
  template <template <T> class... TT> void templates(TT<1>...) {}
};
int main() {
  converted(Sized<int, 3>());
  converted_result<Sized>(1);
  converted_pack(Longs<int, 1, 1>());
  one(Many<int>(), Many<>());
  nested((Many<char> *)0, (Many<Many<char>, char> *)0, (Many<char> *)0);
  behind(First<int>(), First<int, char, long>());
  values(Ints<1, 2>(), Ints<3>());
  result<Many>();
  Member<Many>().f(Many<int>(), Many<int>());
  unknown<First, int, char>(First<int, char>());
  single(Constrained<int>()), single(Many<int>());
  constrained(Constrained<int>());
  own_type(Values<int, 1>());
  outer_type<int, Int>(Int<1>());
  lists((Outer<Constrained> *)0);
  packs(), packs(Constrained<int>(), Many<int>()), packs(Many<int>());
  Fixed<int, int>().values<1, 2>();
  Fixed<int, int>().templates(Int<1>(), Int<1>());
}
