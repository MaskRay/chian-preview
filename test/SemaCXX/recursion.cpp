// Programs that made the compiler run or allocate without an end.
// RUN: %S/Inputs/verify.py %s
// RUN: not lamvil++ -fno-clang -w -DBODIES -c %s -o /dev/null 2>&1 | FileCheck %s
// RUN: not lamvil++ -fno-clang -w -DINITIALIZERS -c %s -o /dev/null 2>&1 | FileCheck %s
// CHECK: error: recursive template instantiation exceeded maximum depth of 1024
#ifdef BODIES
// Each body is read after the one that needs it.
template <class T> struct A { struct B { void f() { typename A<T *>::B b; b.f(); } }; };
void g() { A<int>::B().f(); }
#elif defined INITIALIZERS
template <int N> struct A { static const int value = A<N - 1>::value; };
template struct A<1000>;
int i = A<1000>::value;
#else
namespace elements_that_take_nothing {
struct A {};
A a[] = {0}; // expected-error {{}}
} // namespace elements_that_take_nothing
namespace initializer_that_needs_itself {
struct Tree {
  int n;
  Tree *l = n > 1 ? new Tree{n - 1} : nullptr; // expected-error {{default member initializer for 'l' needed within definition of enclosing class}}
};
Tree t{3};
} // namespace initializer_that_needs_itself
namespace copy_by_value {
template <class T> struct X {
  X();
  X(X<T>, int = 17); // expected-error {{copy constructor must pass its first argument by reference}}
};
void f() { X<int> x; }
} // namespace copy_by_value
namespace constants_that_need_themselves {
constexpr int a = a; // expected-error {{must be initialized by a constant expression}}
constexpr int b(b); // expected-error {{must be initialized by a constant expression}}
} // namespace constants_that_need_themselves
namespace deep {
template <int N> struct Value { static const int value = Value<N - 1>::value + 1; };
template <> struct Value<0> { static const int value = 0; };
template <int N> int f() { return f<N - 1>() + 1; }
template <> int f<0>() { return 0; }
int a[Value<900>::value], b = f<900>();
} // namespace deep
#endif
