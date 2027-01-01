// A defaulted comparison returns bool, or auto for <=>. Outside of its class it must not turn out to be deleted.
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace std {
struct strong_ordering {
  int n;
  constexpr operator int() const { return n; }
  static const strong_ordering equal, greater, less;
};
constexpr strong_ordering strong_ordering::equal = {0};
constexpr strong_ordering strong_ordering::greater = {1};
constexpr strong_ordering strong_ordering::less = {-1};
} // namespace std
enum Bool : bool {};
using B = bool;
struct Bad {
  bool &operator==(const Bad &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'bool &'}}
  const bool operator!=(const Bad &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'const bool'}}
  friend Bool operator==(const Bad &, const Bad &) = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'Bool'}}
  friend int operator!=(const Bad &, const Bad &) = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
  B operator<(const Bad &) const = default;
  void operator>(const Bad &) const = default; // expected-error {{return type for defaulted relational comparison operator must be 'bool', not 'void'}}
  friend auto operator<=(const Bad &, const Bad &) = default; // expected-error {{return type for defaulted relational comparison operator must be 'bool', not 'auto'}}
};
struct Bad2 {
  auto operator==(const Bad2 &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'auto'}}
};
struct Bad3 {
  decltype(auto) operator==(const Bad3 &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'decltype(auto)'}}
};
struct Three {
  const auto operator<=>(const Three &) const = default; // expected-error {{deduced return type for defaulted three-way comparison operator must be 'auto', not 'const auto'}}
};
struct Three2 {
  decltype(auto) operator<=>(const Three2 &) const = default; // expected-error {{deduced return type for defaulted three-way comparison operator must be 'auto', not 'decltype(auto)'}}
};
struct Three3 {
  auto &operator<=>(const Three3 &) const = default; // expected-error {{deduced return type for defaulted three-way comparison operator must be 'auto', not 'auto &'}}
};
struct Three4 {
  auto *operator<=>(const Three4 &) const = default; // expected-error {{deduced return type for defaulted three-way comparison operator must be 'auto', not 'auto *'}}
};
struct Three5 {
  int operator<=>(const Three5 &) const = default;
};
struct Three6 {
  void operator<=>(const Three6 &) const = default;
};
struct Good {
  auto operator<=>(const Good &) const = default;
};
struct Good2 {
  std::strong_ordering operator<=>(const Good2 &) const = default;
  B operator==(const Good2 &) const = default;
};
struct Good3;
bool operator==(const Good3 &, const Good3 &);
int operator!=(const Good3 &, const Good3 &);
struct Good3 {
  friend bool operator==(const Good3 &, const Good3 &);
  friend int operator!=(const Good3 &, const Good3 &);
};
bool operator==(const Good3 &, const Good3 &) = default;
int operator!=(const Good3 &, const Good3 &) = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
struct Outside {
  int operator==(const Outside &) const;
  bool operator!=(const Outside &) const;
};
int Outside::operator==(const Outside &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
bool Outside::operator!=(const Outside &) const = default;
template <class T> struct Ugly {
  T operator==(const Ugly &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
  T operator!=(const Ugly &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
  friend T operator==(const Ugly &, const Ugly &) = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
  friend T operator!=(const Ugly &, const Ugly &) = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
  const T *operator<(const Ugly &) const = default; // expected-error {{return type for defaulted relational comparison operator must be 'bool', not 'const bool *'}} // expected-error {{return type for defaulted relational comparison operator must be 'bool', not 'const int *'}}
};
template struct Ugly<bool>;
Ugly<int> u;
template <class T> struct Never {
  int operator==(const Never &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
  T operator!=(const Never &) const = default; // expected-error {{return type for defaulted equality comparison operator must be 'bool', not 'int'}}
};
Never<int> n;

struct Both {
  int operator==(Both &) const = default; // expected-error {{invalid parameter type for defaulted equality comparison operator; found 'Both &', expected 'const Both &'}}
  bool operator!=(const Both &) const = default;
};
struct N {
  N(int);
};
struct D {
  bool operator==(const D &) const;
  N n;
};
bool D::operator==(const D &) const = default; // expected-error {{defaulting this equality comparison operator would delete it after its first declaration}}
struct E;
bool operator==(const E &, const E &);
struct E {
  friend bool operator==(const E &, const E &);
  N n;
};
bool operator==(const E &, const E &) = default; // expected-error {{defaulting this equality comparison operator would delete it after its first declaration}}

// [class.compare.default]/4: an operator== comes only with a <=> that is defaulted in the class, not with one that a
// template defaults outside of it.
namespace defaulted_outside_of_template {
struct Base {
  constexpr bool operator==(const Base &) const { return true; }
  auto operator<=>(const Base &) const = default;
};
template <class T> struct Derived : Base {
  int v;
  auto operator<=>(const Derived &) const;
};
template <class T> auto Derived<T>::operator<=>(const Derived &) const = default;
static_assert(Derived<int>{{}, 1} == Derived<int>{{}, 2});
template <class T> struct Alone {
  int v;
  auto operator<=>(const Alone &) const;
};
template <class T> auto Alone<T>::operator<=>(const Alone &) const = default;
template <class T> constexpr bool has_equality = requires(const T &a) { a == a; };
static_assert(!has_equality<Alone<int>>);
} // namespace defaulted_outside_of_template
