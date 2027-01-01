// x < y as (x <=> y) < 0, where the second operator is not rewritten again.
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++23
struct A {};
struct B {};
template <class L, class R> struct Op {
  L l;
  R r;
};
template <class T, class U> Op<T, U> operator<=>(T, U);
void endless(A a, B b) {
  a <=> b;
  a < b; // expected-error {{invalid operands to binary expression ('Op<A, B>' and 'int')}}
}
struct S {
  S(int);
  S operator<=>(const S &) const;
};
bool converted(S a, S b) { return a < b; } // expected-error {{invalid operands to binary expression ('S' and 'int')}}
struct C {
  C operator<=>(const C &) const;
};
bool operator<(C, int);
bool operator>(int, C);
struct D : C {
  int operator<=>(int) const;
};
bool valid(C a, C b, D d) { return a < b && d < 1 && 1 >= d; }

namespace several_candidates {
// The == with the operands turned around is better than !=, but not than the == itself.
struct A { template <class T> bool operator==(const T &) const; };
char operator!=(A &&, const A &); // expected-note 0+{{}}
struct B : A {};
B b;
bool turned = B() != b; // expected-error {{use of overloaded operator '!=' is ambiguous}}
bool plain = B() == b;
} // namespace several_candidates

namespace found_twice {
// Members of two bases of one type are an error also if another operator would be chosen.
struct C { int operator+(int) const; int operator==(int) const; }; // expected-note 0+{{}}
struct C1 : C {}; struct C2 : C {}; struct D : C1, C2 {};
struct V1 : virtual C {}; struct V2 : virtual C {}; struct V : V1, V2 {};
char operator+(const D &, int); char operator+(const V &, int); char operator==(const D &, int);
D d; V v;
int sum = d + 1; // expected-error {{found in multiple base-class subobjects}}
int turned_equal = 1 == d; // expected-error {{found in multiple base-class subobjects}}
int virtual_sum = v + 1;
template <class T> concept Adds = requires(T t) { t + 1; };
static_assert(!Adds<D> && Adds<V>);
#if __cplusplus > 202002
struct S { static int operator[](int) { return 1; } };
struct S1 : S {}; struct S2 : S {}; struct SS : S1, S2 {};
int found_static = SS()[1];
#endif
} // namespace found_twice

// An operator == of a base is not reversed if the class of the right operand has a corresponding operator !=.
namespace corresponding_in_derived_class {
template <class T, class U> concept Comparable = requires(const T &t, const U &u) { t == u; };
struct Base {
  bool operator==(int) const;
  template <class T> bool operator==(T *) const;
};
struct Without : Base {};
struct NotEqual : Base {
  bool operator!=(int) const;
  template <class T> requires(sizeof(T) > 1) bool operator!=(T *) const;
};
struct Hidden : NotEqual {
  bool operator!=(char) const;
};
struct Using : Base {
  using Base::operator==;
  bool operator!=(int) const;
};
static_assert(Comparable<int, Without> && !Comparable<int, NotEqual>);
static_assert(Comparable<int, Hidden>);
// The heads of the two templates differ.
static_assert(Comparable<int *, NotEqual>);
struct AnyBase {
  template <class T> bool operator==(const T &) const;
};
struct AnyWithout : AnyBase {};
struct AnyNotEqual : AnyBase {
  template <class T> bool operator!=(const T &) const;
};
// Constraints do not accept that an operator is ambiguous with its reversed form.
static_assert(!Comparable<AnyWithout, AnyWithout> && Comparable<AnyNotEqual, AnyNotEqual>);
struct WithNotEqual {
  bool operator==(int) const;
  bool operator!=(int) const;
};
struct UsingEqual : WithNotEqual {
  using WithNotEqual::operator==;
};
struct UsingNotEqual : WithNotEqual {
  using WithNotEqual::operator!=;
  bool operator==(int) const;
};
struct UsingWithout : Without {
  using Without::operator==;
};
struct UsingHidden : WithNotEqual {
  using WithNotEqual::operator==;
  bool operator!=(char) const;
};
static_assert(Comparable<int, UsingWithout> && Comparable<int, UsingHidden>);
#ifdef __lamvil__
// The search in the class finds what a using-declaration names, and the members of a base. clang ignores the former and
// reverses each == that a using-declaration names.
static_assert(!Comparable<int, Using> && !Comparable<int, UsingEqual> && !Comparable<int, UsingNotEqual>);
#endif
} // namespace corresponding_in_derived_class

// For the ranking, a function that a using-declaration names is a member of the derived class, also if it is rewritten.
namespace named_and_rewritten {
struct A {
  bool operator==(A) const;
  operator int() const;
};
struct B : virtual A {
  using A::operator==;
  B(int);
};
template <class T, class U> concept Different = requires(T t, U u) { t != u; };
static_assert(!Different<B &, B> && !Different<B &, const B &>);
} // namespace named_and_rewritten

// A defaulted comparison is deleted if its operator is ambiguous with the reversed form.
namespace defaulted_and_ambiguous {
template <class T> concept Equal = requires(T &a, const T &b) { a == b; };
template <class T> concept Different = requires(T &a, const T &b) { a != b; };
struct Member {
  bool operator==(const Member &);
};
struct ByValue {
  Member m;
  friend bool operator==(ByValue, ByValue) = default; // expected-warning 0+{{implicitly deleted}} expected-note 0+{{}}
};
static_assert(!Equal<ByValue>);
struct Secondary {
  friend bool operator==(Secondary &, const Secondary &);
  friend bool operator!=(Secondary, Secondary) = default; // expected-warning 0+{{implicitly deleted}} expected-note 0+{{}}
};
static_assert(Equal<Secondary> && !Different<Secondary>);
struct Converted {
  operator bool() const;
  friend bool operator!=(Converted, Converted) = default; // expected-warning 0+{{implicitly deleted}} expected-note 0+{{}}
};
bool operator==(const Converted &, const int &); // expected-note 0+{{}}
bool test(Converted a, Converted b) { return a != b; } // expected-error {{deleted}}
struct Valid {
  friend bool operator==(const Valid &, const Valid &);
  friend bool operator!=(Valid, Valid) = default;
};
static_assert(Different<Valid>);
} // namespace defaulted_and_ambiguous

// A deleted member operator== is a candidate for != too. Here it is better than the one of the base.
namespace deleted_for_not_equal {
struct Base {
  Base(int);
  friend bool operator==(Base, Base);
};
struct Derived : Base {
  Derived(int i) : Base(i) {}
  bool operator==(const Derived &) const = delete; // expected-note 0+{{}}
};
bool test(Derived d) { return d != 2; } // expected-error {{deleted}}
} // namespace deleted_for_not_equal

// A type requirement checks its template arguments in a substitution, also in the body of a function, where the
// ambiguity with the reversed operator is not accepted.
namespace type_requirement {
template <bool B> struct Bool {};
struct Ambiguous {
  constexpr Ambiguous(int) {}
  constexpr bool operator==(int) const { return true; }
  constexpr operator int() const { return 0; }
};
template <class T> void f() {
  static_assert(!requires { typename Bool<(static_cast<void>(T(1) == T(2)), true)>; });
}
template void f<Ambiguous>();
} // namespace type_requirement
