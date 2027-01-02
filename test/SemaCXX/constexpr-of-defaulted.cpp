// What can be constexpr only since C++20, C++23 or C++26.
// RUN: %S/Inputs/verify.py %s -std=c++17
struct Plain { Plain(); };
struct Member {
  Plain p;
  constexpr Member() = default; // expected-error {{constexpr}}
  constexpr Member(const Member &) = default;
};
struct Uninitialized { int i; constexpr Uninitialized() = default; }; // expected-error {{constexpr}}
struct Initialized { int i = 0; constexpr Initialized() = default; };
union OneOf { int i; constexpr OneOf() = default; }; // expected-error {{constexpr}}
union Empty { constexpr Empty() = default; };
union InitializedUnion { int i = 0, *p; constexpr InitializedUnion() = default; };
template <class T> struct Pattern { T t; constexpr Pattern() = default; };
Pattern<Plain> of_pattern;
struct Later { Plain p; Later(); };
constexpr Later::Later() = default; // expected-error {{constexpr declaration of}}
constexpr Empty empty;
union ImplicitlyEmpty {};
struct WithEmpty { ImplicitlyEmpty e; constexpr WithEmpty() = default; };
// [dcl.constexpr], until P3533
struct Base {};
struct Virtual : virtual Base { Virtual(int); };
struct Direct : virtual Base {
  constexpr Direct(int) {} // expected-error {{not allowed in}}
};
struct Inherited : Virtual {
  constexpr Inherited() : Virtual(1) {} // expected-error {{not allowed in}}
};
struct VirtualDefaulted : virtual Base {
  constexpr VirtualDefaulted() = default; // expected-error {{constexpr}}
};
template <class T> struct Derived : T { constexpr Derived(int) : T(1) {} };
Derived<Virtual> of_derived(1);
// Before C++20 the class of an enumerator has to be a base, too.
struct Enumerators { enum E { e }; };
template <class T> struct EnumeratorsOf { enum E { e }; };
struct FromBase : Enumerators { using Enumerators::e; };
struct FromOther { using Enumerators::e; }; // expected-error {{which is not a base class of}}
struct FromTemplate { using EnumeratorsOf<int>::e; }; // expected-error {{which is not a base class of}}
struct WithDestructor { constexpr ~WithDestructor(); }; // expected-error {{destructor cannot be declared constexpr}}
template <class T> struct Of { constexpr ~Of() {} }; // expected-error {{destructor cannot be declared constexpr}}
