// RUN: %S/Inputs/verify.py %s -std=c++20
// Deduction needs the exact type of a value, constraints name concepts of types, members of templates are declared in them.
int a;
int &&&r1 = a; // expected-error {{'r1' declared as a reference to a reference}}
int &&&r2 = a; // expected-error {{'r2' declared as a reference to a reference}}
int &&r3 = a; // expected-error {{rvalue reference to type 'int' cannot bind to lvalue of type 'int}}
template <class T, class U>
concept C2 = true;
template <C2 T> void c1(); // expected-error {{'C2' requires more than 1 template argument; provide the remaining arguments explicitly to use it here}}
template <int N>
concept CI = true;
template <CI T> void c2(); // expected-error {{concept named in type constraint is not a type concept}}
template <template <class> class>
concept CT = true;
template <CT T> void c3(); // expected-error {{concept named in type constraint is not a type concept}}
struct B1 {
  void g();
  static int n;
  enum { k };
};
struct B2 {
  void g();
  static int n;
  int k;
};
struct D : B1, B2 {
  void f() {
    g(); // expected-error {{member 'g' found in multiple base classes of different types}}
    n = 1; // expected-error {{member 'n' found in multiple base classes of different types}}
    (void)k; // expected-error {{member 'k' found in multiple base classes of different types}}
    (void)&D::g; // expected-error {{member 'g' found in multiple base classes of different types}}
  }
};
void d1(D d) {
  d.g(); // expected-error {{member 'g' found in multiple base classes of different types}}
  d.n = 2; // expected-error {{member 'n' found in multiple base classes of different types}}
}
template <int I> struct AI {};
template <short I> struct AS {};
template <short I> void e1(AI<I>);
template <int I> void e2(AS<I>);
template <int I> void e3(int (&)[I]);
template <class T, T I> void e4(AI<I>);
void e() {
  e1(AI<3>()); // expected-error {{no matching function for call to 'e1}}
  e2(AS<3>()); // expected-error {{no matching function for call to 'e2}}
  int x[3];
  e3(x);
  e4<long>(AI<3>()); // expected-error {{no matching function for call to 'e4}}
  e4<int>(AI<3>());
}
template <class T> struct P1 {
  void f();
};
template <class T> struct P1<T *> {
  void g();
};
template <class T> void P1<T *>::f() {} // expected-error {{out-of-line definition of 'f' does not match any declaration in 'P1<T *>}}
template <class T> void P1<T &>::f() {} // expected-error {{nested name specifier 'P1<}}
template <class T> void P1<T>::g() {} // expected-error {{out-of-line definition of 'g' does not match any declaration in 'P1<T>}}
template <class T> void P1<T *>::g() {}
template <class T> struct S1 {
  int f() {
    switch (T()) {
    case 1:
    case 2:
    case 1:
      return 0;
    }
    return 1;
  }
};
template <class T> void s2(int i) {
  switch (i) {
  case 3:
  case sizeof(T):
  case 3:;
  }
}
template <class T> void s3(int i) {
  int z[-1]; // expected-error {{'z' declared as an array with a negative size}}
  T t[-2]; // expected-error {{'t' declared as an array with a negative size}}
  switch (undeclared) { default:; } // expected-error {{use of undeclared identifier 'undeclared}}
}
struct NC {
  NC(const NC &) = delete;
  NC();
  NC f() { return *this; } // expected-error {{call to deleted constructor of 'NC}}
  NC g() {
    NC n;
    return n; // expected-error {{call to deleted constructor of 'NC}}
  }
};
void v1() { return 3; } // expected-error {{void function 'v1' should not return a value}}
template <class T> void v2() { return 3; } // expected-error {{void function 'v2' should not return a value}}
template <class T> void v3() {
  T t;
  return t;
}
template <class T> int v4() { return; } // expected-error {{non-void function 'v4' should return a value}}
static __thread int th1 = 3;
int fn();
thread_local int th3 = fn();
struct Z {
  Z();
};
struct Outer {
  template <class V> struct Inner;
};
template <class V> struct O2 {
  class Inner;
};
struct Outer::Nope; // expected-error {{forward declaration of struct cannot have a nested name specifier}} expected-error {{no struct named 'Nope' in 'Outer}}
bool operator==(int *, int); // expected-error {{overloaded 'operator==' must have at least one parameter of class or enumeration type}}
template <class X> bool operator==(X *, int);
template <class X> bool operator!=(X, int);
struct F1 {
  friend int bar(int x = 3); // expected-error {{friend declaration specifying a default argument must be a definition}}
  friend int baz(int x = 3) { return x; }
};
struct F2 {
  template <int N> friend void ::droid(); // expected-error {{friend declaration of 'droid' does not match any declaration in the global namespace}}
  friend void ::droid2(); // expected-error {{friend declaration of 'droid2' does not match any declaration in the global namespace}}
};

// A parameter cannot have the type void.
namespace void_parameters {
template <class T> concept One = requires(T t) { true; };
template <class T> concept Const = requires(const T, int) { true; };
template <class T> concept Pointer = requires(T *t) { true; };
static_assert(One<int> && !One<void> && !One<const void> && Const<int> && !Const<void> && Pointer<void>);
using V = void;
static_assert(requires(V) { true; });
template <class... T> void f() requires(requires(T x) { true; } && ...);
void g() {
  f<int>();
  f<int, void>(); // expected-error {{no matching function for call to 'f'}}
}
} // namespace void_parameters

// A member that another class has as a template: what the object is tells whether "<" begins arguments.
namespace members_like_templates {
struct Templates {
  template <class T> int x();
  template <bool B> int f();
};
struct S { int x; };
template <class T> concept Between = requires(T a) { a.x < 1 && a.x > -1; };
static_assert(Between<S> && requires(S a) { a.x < 1 && a.x > -1; });
void two(bool, bool);
template <class T> bool compare(T t, S s, S *p) {
  two(s.x < 1, s.x > (2));
  return s.x < 1 && p->x > -1 && t.x < 1 && t.x > -1;
}
bool b = compare(S(), S(), nullptr);
// "&&" at the end of a type is no operator, and a function can have the same name as a template.
template <class T> struct Holder;
struct Checks {
  static bool check();
  template <class... T> static bool check();
};
struct Smart { Checks *operator->(); };
template <class T> struct Calls {
  template <class... A> bool call(Checks c, Checks *p, Smart s, A &&...) {
    return p->check<A &&...>() && c.check<Holder<T &&>>() && c.check<T, A...>() && s->check<T &&, T>();
  }
};
bool called = Calls<int>().call(Checks(), nullptr, Smart(), 1, 'a');
int call(Templates t, Templates *p) { return t.x<int>() + t.f<true && false>() + p->f<true || false>(); }
} // namespace members_like_templates

// The type of X is no parameter of the class around.
namespace constraints_of_values {
template <class T> concept C = sizeof(T) >= 1;
template <class T> struct S {
  template <C auto X> static int f() requires(sizeof(T) > 0);
  template <auto X> static int f() requires C<T>;
  template <C auto X> static int g();
  template <auto X> static int g();
};
int i = S<int>::f<1>(); // expected-error {{call to 'f' is ambiguous}}
int j = S<int>::g<1>();
} // namespace constraints_of_values
// The conversion of a closure to a pointer has the constraints of its operator().
namespace conversions_of_closures {
int takes_pointer(void (*)(int));
char takes_pointer(...);
template <class T> constexpr int size() {
  auto l = [](int) requires(sizeof(T) == 4) {};
  return sizeof(takes_pointer(l));
}
static_assert(size<int>() == sizeof(int) && size<char>() == 1);
template <class T> void use() {
  auto l = [](int) requires(sizeof(T) == 4) {};
  l(1);                 // expected-error {{no matching function for call to object of type}}
  void (*p)(int) = l;   // expected-error {{no viable conversion from}}
}
template void use<int>();
template void use<char>(); // expected-note {{in instantiation of}}
} // namespace conversions_of_closures

namespace broken_constraint_var {
constexpr bool bad_init = "x" + 1.0f; // expected-error {{invalid operands to binary expression}}
template <class T> concept BadConcept = bad_init;
template <class T> requires bad_init void f1() {}
template <class T> requires BadConcept<T> void f2() {}
void call() {
  f1<int>(); // expected-error {{no matching function for call to 'f1'}}
  f2<int>(); // expected-error {{no matching function for call to 'f2'}}
}
} // namespace broken_constraint_var

// [temp.constr.atomic]/3: a constraint is not satisfied if an argument for a parameter that it names is invalid.
namespace invalid_arguments {
struct Plain {};
struct Nested {
  using type = int;
  static constexpr int n = 1;
};
template <class T> concept NoMember = !requires { typename T::x; };
template <class T> concept OfNested = NoMember<typename T::type>;
template <class T> concept OfPointer = OfNested<T *> || false;
static_assert(OfNested<Nested> && !OfNested<Plain> && !OfPointer<Nested>);
template <int N> concept NoArray = !requires { new int[N - 2]; };
template <class T> concept OfValue = NoArray<T::n>;
static_assert(OfValue<Nested> && !OfValue<Plain>);
template <class T, class U> concept NamesFirst = !(sizeof(T) == 99);
static_assert(NamesFirst<int, int>);
template <class T> concept OtherIsInvalid = NamesFirst<int, typename T::type>;
static_assert(OtherIsInvalid<Plain>);
} // namespace invalid_arguments

namespace destructor_names {
struct A {};
using Reference = A &;
using Const = const A;
using Number = int;
void destroy(A a) {
  a.~Const();
  a.~Reference(); // expected-error {{in object destruction expression does not match the type}}
  a.~Number();    // expected-error {{in object destruction expression does not match the type}}
}
template <class T> concept Destructible = requires(T &x) { x.~T(); };
static_assert(Destructible<A> && Destructible<int> && !Destructible<A &> && !Destructible<int &>);
} // namespace destructor_names
