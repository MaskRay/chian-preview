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
