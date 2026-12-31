// RUN: %S/Inputs/verify.py %s -std=c++20
// Operators for enumerations; <=> with other result types and classes with wider numbers.
namespace std {
struct strong_ordering {
  int n;
  constexpr operator int() const { return n; }
  static const strong_ordering less, equal, greater;
};
constexpr strong_ordering strong_ordering::less{-1}, strong_ordering::equal{0},
    strong_ordering::greater{1};
} // namespace std
struct rev {
  int n;
  constexpr explicit rev(std::strong_ordering o) : n(-o.n) {}
  constexpr operator int() const { return n; }
};
struct B {
  int a, b[2];
  friend rev operator<=>(const B &, const B &) = default;
};
static_assert((B{1, 2, 3} <=> B{1, 2, 4}).n == 1);
static_assert((B{1, 2, 3} <=> B{1, 2, 3}).n == 0);
static_assert(B{1, 2, 3} >= B{1, 2, 4});
enum class E { e };
struct X {
  template <class T> X(T);
};
int operator~(X);
template <class T> int operator%(X, T);
int operator+(X, E);
int a1 = ~E::e; // expected-error {{invalid argument type 'E' to unary expression}}
int a2 = E::e % 0; // expected-error {{invalid operands to binary expression ('E' and 'int')}}
int a3 = 0 % E::e;
int a4 = E::e + 0; // expected-error {{invalid operands to binary expression ('E' and 'int')}}
int a5 = 0 + E::e;
struct S5 {
  operator int() const;
  typedef void (*fp)();
  operator fp() const;
};
auto r1 = S5() <=> S5();
template <class T> struct N {
  struct M {};
  operator M *();
};
template <class T> struct D : N<T> {
  using N<T>::operator typename N<T>::M *;
  operator typename N<T>::M *();
};
auto s = *D<int>();
// <=> takes the value of a conversion function before it is promoted.
struct Bool { operator bool() const; };
auto both_bool = Bool() <=> Bool();
auto one_bool = Bool() <=> 1; // expected-error {{invalid operands to binary expression}}
