// Constructors name private members of their class, also when its arguments are deduced from them.
// RUN: %S/Inputs/verify.py %s -std=c++20
int two[2];
template <class T> class Private {
  using Type = T;
  static constexpr int size = 2;
  struct Nested {
    using Type = T;
  };

public:
  Private(Type);
  Private(Type, typename Nested::Type);
  template <class U> Private(Type, U (&)[size]) requires(size == 2);
  template <int N = size> Private(T, char *);
};
Private p1(1), p2(1, 2), p3(1, two), p5(1, (char *)nullptr);
Private p4 = 'a';
static_assert(__is_same(decltype(p4), Private<char>));
template <class T> void function() { Private p(T{}); }
template void function<int>();
template <class T> class Protected {
protected:
  using Type = T;
};
template <class T> class Derived : Protected<T> {
  using Type = typename Protected<T>::Type;

public:
  Derived(T, Type);
};
Derived d(1, 2);

template <class T> class PrivateConstructor {
  PrivateConstructor(T);
};
PrivateConstructor c(1); // expected-error {{calling a private constructor of class 'PrivateConstructor<int>'}}
template <class T> struct Other {
  Other(T, typename T::Type);
};
Other o(p1, 1); // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'Other'}}

// Whether braces can be left out and a string is an array follows from the class template, not from the alias.
namespace aggregates_with_arrays {
template <class T, int N> struct Array {
  T elements[N];
};
template <class T> using Three = Array<T, 3>;
template <int N> using Chars = Array<char, N>;
template <class T, int N> struct Outer {
  Array<T, N> array;
  T last;
};
template <class T> using OuterOfTwo = Outer<T, 2>;
template <class T, class U> struct Pair {
  T elements[3];
  U other;
};
template <class U> using CharPair = Pair<char, U>;
template <class T, class U> constexpr bool is_same = false;
template <class T> constexpr bool is_same<T, T> = true;
static_assert(is_same<decltype(Three{"ab"}), Array<char, 3>> && is_same<decltype(Chars{"ab"}), Array<char, 3>>);
static_assert(is_same<decltype(Three{{1, 2, 3}}), Array<int, 3>>);
static_assert(is_same<decltype(OuterOfTwo{{1, 2}, 3}), Outer<int, 2>>);
Three wrong_length{"abc"}; // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'Three'}}
Three without_braces{1, 2, 3}; // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'Three'}}
OuterOfTwo elided{1, 2, 3}; // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'OuterOfTwo'}}
CharPair string_as_element{"ab", 1}; // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'CharPair'}}
} // namespace aggregates_with_arrays

// The result of a guide gives the arguments of an alias, before their default arguments.
namespace guides_and_default_arguments {
template <class T> struct Fixed {
  template <class V> Fixed(V);
};
template <class T> Fixed(T) -> Fixed<long>;
template <class T> struct Pointer {
  template <class V> Pointer(V);
};
template <class T> Pointer(T) -> Pointer<T *>;
template <class T, class U = short> struct Two {
  template <class V> Two(V);
};
template <class T> Two(T) -> Two<T, T>;
template <class T, class U = short> struct Unknown {};
template <class T, class U = int> Unknown(T) -> Unknown<U, T>;
template <class T = int> using AliasOfFixed = Fixed<T>;
template <class T = int> using AliasOfPointer = Pointer<T>;
template <class T = int, class U = int> using Swapped = Two<U, T>;
template <class T, class U = char> using WithoutDefault = Unknown<T, U>;
template <class T, class U> constexpr bool is_same = false;
template <class T> constexpr bool is_same<T, T> = true;
static_assert(is_same<decltype(AliasOfFixed('a')), Fixed<long>>);
static_assert(is_same<decltype(AliasOfPointer('a')), Pointer<char *>>);
static_assert(is_same<decltype(Swapped('a')), Two<char, char>>);
WithoutDefault unknown('a'); // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'WithoutDefault'}}
} // namespace guides_and_default_arguments
