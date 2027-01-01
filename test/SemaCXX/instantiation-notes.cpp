// The notes behind an error in an instance: what asked for it, and for the instances around that.
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -fsyntax-only %s > %t 2>&1
// RUN: FileCheck %s --implicit-check-not=note: < %t
struct A {};
template <class T> struct S {
  void f() { T::missing(); }
  struct Inner { typename T::type y; };
};
template <class T> int g() { S<T> s; s.f(); return 0; }
template <class T> struct H { int h() { return g<T>(); } };
template <int N> constexpr int shifted = 1 << N;
template <class T> struct Base { typename T::type t; };
template <class T> struct Derived : Base<T> {};
template <class T> struct Explicit { void m() { T::bad(); } };
template <class T> void generic() { auto l = [](auto x) { x.no(); }; l(T()); }
// How often a template nests does not matter: ten notes at most.
template <int N> int nested() { return nested<N - 1>(); }
template <> int nested<0>() = delete;
template <class T> struct Member { T t = T::init; };

// CHECK:      :7:30: error: no type named 'type' in 'A'
// CHECK-NEXT: :[[#@LINE+1]]:13: note: in instantiation of member class 'S<A>::Inner' requested here
S<A>::Inner inner;
// CHECK:      :11:32: error: {{.*}} (shift count 40 for a type of 32 bits)
// CHECK-NEXT: :[[#@LINE+1]]:9: note: in instantiation of variable template specialization 'shifted<40>' requested here
int s = shifted<40>;
// CHECK:      :12:46: error: no type named 'type' in 'A'
// CHECK-NEXT: :13:37: note: in instantiation of template class 'Base<A>' requested here
// CHECK-NEXT: :[[#@LINE+1]]:12: note: in instantiation of template class 'Derived<A>' requested here
Derived<A> d;
// CHECK:      :19:45: error: no member named 'init' in 'A'
// CHECK-NEXT: :[[#@LINE+1]]:11: note: in instantiation of member function 'Member<A>::Member' requested here
Member<A> m;
// CHECK:      :14:52: error: no member named 'bad' in 'A'
// CHECK-NEXT: :[[#@LINE+1]]:17: note: in instantiation of member function 'Explicit<A>::m' requested here
template struct Explicit<A>;
// Functions are instantiated at the end of the file.
// CHECK:      :15:61: error: member reference base type 'int' is not a structure or union
// CHECK-NEXT: :15:70: note: {{.*}} function template specialization '(lambda)::operator()<int>' requested here
// CHECK-NEXT: :[[#@LINE+1]]:14: note: in instantiation of function template specialization 'generic<int>' requested here
int main() { generic<int>(); }
// CHECK:      :6:17: error: no member named 'missing' in 'A'
// CHECK-NEXT: :9:40: note: in instantiation of member function 'S<A>::f' requested here
// CHECK-NEXT: :10:48: note: in instantiation of function template specialization 'g<A>' requested here
// CHECK-NEXT: :[[#@LINE+1]]:16: note: in instantiation of member function 'H<A>::h' requested here
int h = H<A>().h();
// CHECK:      :17:40: error: call to deleted function 'nested'
// CHECK-COUNT-5: :17:40: note: in instantiation of function template specialization 'nested<{{[1-5]}}>' requested here
// CHECK-NEXT: note: (skipping 2 contexts in backtrace)
// CHECK-COUNT-4: :17:40: note: in instantiation of function template specialization 'nested<{{8|9|10|11}}>' requested here
// CHECK-NEXT: :[[#@LINE+1]]:9: note: in instantiation of function template specialization 'nested<12>' requested here
int n = nested<12>();
// CHECK-NEXT: :18:17: note: 'nested' has been explicitly marked deleted here
