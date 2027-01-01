// RUN: %S/Inputs/verify.py %s -std=c++20
struct Other { int a; };
enum E { e };
bool operator==(E, E) = default; // expected-error {{invalid parameter type for non-member defaulted equality comparison operator; found 'E'}}
struct A {
  int a;
  friend bool operator==(const A &, const A &) = default;
  friend bool operator!=(const A &, const Other &) = default; // expected-error {{parameters for defaulted equality comparison operator must have the same type}}
  friend bool operator==(Other, Other) = default; // expected-error {{invalid parameter type for defaulted equality comparison operator; found 'Other', expected 'const A &' or 'A'}}
  bool operator<=(const A &&) const = default; // expected-error {{invalid parameter type for defaulted relational comparison operator; found 'const A &&', expected 'const A &'}}
  bool operator>=(const A &) const volatile = default; // expected-error {{defaulted comparison function must not be volatile}}
  bool operator<(const A &) const && = default; // expected-error {{ref-qualifier '&&' is not allowed on a defaulted comparison operator}}
  bool operator>(const A &) = default; // expected-error {{defaulted member relational comparison operator must be const-qualified}}
  template <class T = void> bool operator==(const A &) const = default; // expected-error {{comparison operator template cannot be defaulted}}
};
struct NoFriend { int a; };
bool operator==(const NoFriend &, const NoFriend &) = default; // expected-error {{equality comparison operator is not a friend of 'NoFriend'}}
struct Friend {
  int a;
  friend bool operator==(const Friend &, const Friend &);
};
bool operator==(const Friend &, const Friend &) = default;
struct ByValue {
  int a;
  friend bool operator==(ByValue, ByValue) = default;
};

// A defaulted secondary comparison is deleted unless it is rewritten.
namespace defaulted_secondary {
struct Hidden {
  int operator<=>(const Hidden &) const;
  friend bool operator>(const Hidden &, const Hidden &);
  bool operator>(const Hidden &) const = default;
  bool operator<(const Hidden &) const = default;
};
bool hidden(const Hidden &a) {
  return a.operator<(a) && a.operator>(a); // expected-error {{delete}}
}
struct Compared {
  operator bool() const;
  int operator<=>(const Compared &) const;
  bool operator==(const Compared &) const;
  bool operator>(const Compared &) const = default;
  bool operator!=(const Compared &) const = default;
};
bool compared(const Compared &a) { return a > a && a != a; }
} // namespace defaulted_secondary

// A class with references or variant members has no defaulted comparison.
namespace no_member_to_compare {
struct Reference {
  int &r;
  bool operator==(const Reference &) const = default;
};
struct Variant {
  struct {
    union { int i; };
  };
  bool operator==(const Variant &) const = default;
};
union Union {
  int i;
  friend bool operator==(const Union &, const Union &) = default;
};
union Empty {
  bool operator==(const Empty &) const = default;
};
struct Part {
  Variant v;
  bool operator==(const Part &) const = default;
};
template <class T> constexpr bool can_compare = requires(const T &t) { t == t; };
static_assert(!can_compare<Reference> && !can_compare<Variant> && !can_compare<Union> && !can_compare<Part>);
static_assert(can_compare<Empty>);
struct Anonymous {
  struct {
    int i;
    struct { int a[2]; };
  };
  int : 3, j;
  constexpr Anonymous(int i, int a, int j) : i(i), a{0, a}, j(j) {}
  bool operator==(const Anonymous &) const = default;
};
static_assert(Anonymous(1, 2, 3) == Anonymous(1, 2, 3) && Anonymous(1, 2, 3) != Anonymous(0, 2, 3));
static_assert(Anonymous(1, 2, 3) != Anonymous(1, 0, 3) && Anonymous(1, 2, 3) != Anonymous(1, 2, 0));
} // namespace no_member_to_compare
