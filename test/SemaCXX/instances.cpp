// Fields and bases of class instances of which a program only names a member.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct U;
template <class T> struct Y { T m; }; // expected-error {{field has incomplete type 'U'}}
template <class T> struct Undefined;

namespace direct {
template <class T> struct X { using type = int; T m; }; // expected-error {{field has incomplete type 'U'}}
X<U>::type i;
} // namespace direct
namespace of_void {
template <class T> struct X { using type = int; T m; }; // expected-error {{field has incomplete type 'void'}}
X<void>::type i;
} // namespace of_void
namespace of_function {
template <class T> struct X { using type = int; T m; }; // expected-error {{data member instantiated with function type 'int ()'}}
X<int()>::type i;
} // namespace of_function
namespace array {
template <class T> struct X { using type = int; T m[2]; }; // expected-error {{field has incomplete type 'U'}}
X<U>::type i;
} // namespace array
namespace nested {
template <class T> struct X { using type = int; Y<T> m; };
X<U>::type i;
} // namespace nested
namespace twice_nested {
struct U;
template <class T> struct Z { T m; }; // expected-error {{field has incomplete type 'twice_nested::U'}}
template <class T> struct X { using type = int; Z<Z<T>> m; };
X<U>::type i;
} // namespace twice_nested
namespace self {
template <class T> struct X { using type = int; X m; }; // expected-error {{field has incomplete type}}
X<int>::type i;
} // namespace self
namespace undefined_template {
template <class T> struct X { using type = int; Undefined<T> m; }; // expected-error {{implicit instantiation of undefined template 'Undefined<int>'}}
X<int>::type i;
Undefined<char> v; // expected-error {{implicit instantiation of undefined template 'Undefined<char>'}}
int s = sizeof(Undefined<short>); // expected-error {{implicit instantiation of undefined template 'Undefined<short>'}}
int f(Undefined<long> *p) { return p->x; } // expected-error {{implicit instantiation of undefined template 'Undefined<long>'}}
struct D : Undefined<double> {}; // expected-error {{implicit instantiation of undefined template 'Undefined<double>'}}
template <class T> struct Spec;
template <> struct Spec<void>;
int e = sizeof(Spec<void>); // expected-error {{invalid application of 'sizeof' to an incomplete type}}
} // namespace undefined_template
namespace completed_later {
struct V;
template <class T> struct X { using type = int; T m; }; // expected-error {{field has incomplete type 'completed_later::V'}}
X<V>::type i;
struct V {};
} // namespace completed_later
namespace abstract {
struct A { virtual void f() = 0; };
template <class T> struct X { using type = int; T m; }; // expected-error {{field type 'abstract::A' is an abstract class}}
X<A>::type i;
template <class T> struct D : T {};
template <class T> struct Z { using type = int; D<T> m; }; // expected-error {{is an abstract class}}
Z<A>::type j;
} // namespace abstract
namespace bit_field {
template <class T> struct X { using type = int; T m : 40; }; // expected-error {{bit-field 'm' has non-integral type 'int *'}}
X<int *>::type i;
template <class T> struct Z { using type = int; T m : 3; T z : 0; }; // expected-error {{named bit-field 'z' has zero width}}
Z<int>::type j;
} // namespace bit_field
namespace assertion {
template <class T> struct X { using type = int; static_assert(sizeof(T) == 1); }; // expected-error {{static assertion failed}}
X<int>::type i;
} // namespace assertion
namespace bases {
struct F final {};
template <class T> struct X : T { using type = int; }; // expected-error {{is marked 'final'}} expected-error {{base class has incomplete type}}
X<F>::type i;
X<U>::type j;
struct V;
template <class T> struct B { T m; }; // expected-error {{field has incomplete type 'bases::V'}}
template <class T> struct Z : B<T> { using type = int; };
Z<V>::type k;
} // namespace bases
namespace overriding {
struct V { virtual int f(); };
template <class T> struct X : V { using type = int; T f(); }; // expected-error {{virtual function 'f' has a different return type ('long') than the function it overrides (which has return type 'int')}}
X<long>::type i;
struct W { virtual int f() final; };
template <class T> struct Z : W { using type = int; int f(); }; // expected-error 1+ {{declaration of 'f' overrides a 'final' function}}
Z<int>::type j;
template <class T> struct N { using type = int; void f(T) override; }; // expected-error {{only virtual member functions can be marked 'override'}}
N<int>::type k;
} // namespace overriding

// A class that does not have the member is still instantiated to find that out.
namespace without_the_member {
template <class T> concept HasMember = requires { T::member; };
template <class T> concept HasType = requires { typename T::member; };
template <class T> struct Field {
  T value; // expected-error {{field has incomplete type 'void'}}
};
template <class T> struct Asserts {
  static_assert(sizeof(T) == 1); // expected-error {{static assertion failed}}
};
static_assert(!HasMember<Field<void>>);
static_assert(!HasType<Asserts<int>>);

// These have no error.
template <class T> struct OnlyNames {
  T *pointer;
  T returns();
  T (*function)();
  T (OnlyNames::*member_function)();
  using Function = T();
  struct Nested { T value; };
  template <class U> struct Template { T value; U other; };
  T body() { T *p = nullptr; return static_cast<T>(0); }
};
template <class T> struct Special { T value; };
template <> struct Special<void> {};
template <class T> struct Declared;
struct Own { using Type = Field<Own>; };
static_assert(!HasMember<OnlyNames<void>> && !HasType<OnlyNames<void>>);
static_assert(!HasMember<Special<void>> && !HasMember<Declared<void>> && !HasMember<Field<int>>);
static_assert(!HasMember<Own::Type> && !HasMember<int>);
Field<void> *not_instantiated;
Field<void> &alsoNot(Field<void> *);

// While the class is defined.
template <class T> struct Asks {
  static constexpr bool has() { return HasMember<T>; }
};
template <class T> struct Derived : Asks<Derived<T>> { T value; };
static_assert(!Derived<int>::has());
}
