// What can be instantiated explicitly, and where.
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: not lamvil -fno-clang -std=c++20 -DLAMVIL_ONLY -ferror-limit=0 -c %s -o /dev/null 2>&1 | FileCheck %s
namespace a {
template <class T> struct A { void f(); };
template <class T> void A<T>::f() {}
template <class T> void f(T) {}
template <class T> int v = 0;
struct P {};
void p();
}
void local() {
  template struct a::A<int>; // expected-error {{expected}}
  int i;
  template <> struct a::A<char> {}; // expected-error {{templates can only be declared in namespace or class scope}}
  int k;
}
struct C {
  template <class T> struct N {};
  template <class T> void m(T) {}
  template <class T> static constexpr int s = 0;
  template struct N<int>; // expected-error {{expected '<'}}
  template struct a::A<int>; // expected-error {{expected '<'}}
  template void m(int); // expected-error {{expected '<'}}
  template <> struct N<char> {};
  template <> void m(char) {}
  template <> constexpr int s<char> = 1;
  int last;
};
template struct a::P; // expected-error {{explicit instantiation of non-templated type '}}
template void a::p(); // expected-error {{explicit instantiation of 'p' does not refer to a function template, variable template, member function, member class, or static data member}}
template struct a::A; // expected-error {{template 'A' cannot be referenced with the 'struct' specifier}}
template class a::A<long> {}; // expected-error {{explicit template instantiation cannot have a definition; if this definition is meant to be an explicit specialization, add '<>' after the 'template' keyword}}
template int a::v<long> = 3; // expected-error {{explicit template instantiation cannot have a definition; if this definition is meant to be an explicit specialization, add '<>' after the 'template' keyword}}
template <class T> using Alias = T;
template <> using Other = int; // expected-error {{explicit specialization of alias templates is not permitted}}
template <class T> using Alias<T *> = T; // expected-error {{partial specialization of alias templates is not permitted}}
template using Other = int; // expected-error {{explicit instantiation of alias templates is not permitted}}
template <class T> using D = a::A<T>;
template struct D<short>; // expected-error {{alias template 'D' cannot be referenced with the 'struct' specifier}}
template <> struct D<unsigned> {}; // expected-error {{cannot specialize a dependent template}}
template <class T> struct D<T *> {}; // expected-error {{cannot specialize a dependent template}}
template enum a::E; // expected-error {{enumerations cannot be explicitly instantiated}}
template struct a::A<int>, b; // expected-error {{expected unqualified-id}}
extern template struct a::A<short>;
template struct a::A<short>;
extern template struct a::A<short>; // expected-error {{explicit instantiation declaration (with 'extern') follows explicit instantiation definition (without 'extern')}}
template inline void a::f(int *); // expected-error {{explicit instantiation cannot be 'inline'}}
template static void a::f(char *); // expected-error {{explicit instantiation cannot have a storage class}}
template struct a::A<double>;
template struct a::A<double>; // expected-error {{duplicate explicit instantiation of 'A<double>'}}
namespace {
template <class T> struct A { void f() {} static int s; struct In { void g() {} }; };
template <class T> int A<T>::s = 0;
template <class T> void f(T) {}
}
template <class T> struct B { void f() {} void h() {} static int s; struct In { void g() {} }; template <class U> void m(U) {} };
template <class T> int B<T>::s = 0;
template <class T> int v = 0;
template <class T> void f2(T) {}
template struct B<int>;
template void B<int>::f(); // expected-error {{duplicate explicit instantiation of 'f'}}
template int B<int>::s; // expected-error {{duplicate explicit instantiation of 's'}}
template void B<int>::In::g(); // expected-error {{duplicate explicit instantiation of 'g'}}
template struct B<long>;
template struct B<long>; // expected-error {{duplicate explicit instantiation of 'B<long>'}}
extern template struct B<short>;
extern template struct B<short>;
template struct B<short>;
extern template void f2(int);
template void f2(int);
extern template void f2(int); // expected-error {{explicit instantiation declaration (with 'extern') follows explicit instantiation definition (without 'extern')}}
template void f2<int>(int); // expected-error {{duplicate explicit instantiation of 'f2<int>'}}
template int v<int>;
template int v<int>; // expected-error {{duplicate explicit instantiation of 'v<int>'}}
extern template int v<int>; // expected-error {{explicit instantiation declaration (with 'extern') follows explicit instantiation definition (without 'extern')}}
template <> void f2(char) {}
template void f2(char);
extern template void f2(char);
template <> struct B<char> {};
template struct B<char>;
template void B<unsigned>::m(int);
template void B<unsigned>::m(int); // expected-error {{duplicate explicit instantiation of 'm<int>'}}
template void B<unsigned>::m(long);
extern template void B<short>::h(); // expected-error {{explicit instantiation declaration (with 'extern') follows explicit instantiation definition (without 'extern')}}
template void B<short>::h(); // expected-error {{duplicate explicit instantiation of 'h'}}
template <class T> struct M { M() {} ~M() {} operator int() { return 0; } M &operator=(const M &) { return *this; } };
template M<int>::M();
template M<int>::~M();
template M<int>::operator int();
template M<int> &M<int>::operator=(const M<int> &);
extern "C++" {
template struct M<long>;
namespace n { template <class T> struct X {}; inline namespace o { template <class T> struct Y {}; namespace p { template <class T> struct Z {}; } } }
}
namespace n { extern "C++" { template struct X<int>; template struct Y<int>; template struct p::Z<int>; template <> struct Y<char>; template <> struct o::Y<char> {}; } }
template struct n::Y<long>;
template struct n::p::Z<long>;
namespace m = n;
void other();
namespace n { template <class T> void other(T) {} using ::other; template void other(int); }
template struct m::X<long>;
template <> struct m::X<char> {};
namespace n { namespace q { using namespace n; template struct X<short>; template struct n::X<unsigned>; } } // expected-error {{explicit instantiation of 'X' not in a namespace enclosing 'n'}} // expected-error {{explicit instantiation of 'n::X' must occur in namespace 'n'}}

namespace constexpr_variables {
template <class T, class U> constexpr bool is_same = false;
template <class T> constexpr bool is_same<T, T> = true;
template constexpr bool is_same<int, int>;
template const bool is_same<int, char>;
extern template constexpr bool is_same<char, char>;
template <class T> struct A { static constexpr int size = sizeof(T); };
template constexpr int A<int>::size;
template constexpr int is_same<long, long>; // expected-error {{type 'const int' of explicit instantiation of 'is_same' does not match expected type 'const bool'}}
template bool is_same<char, int>; // expected-error {{type 'bool' of explicit instantiation of 'is_same' does not match expected type 'const bool'}}
} // namespace constexpr_variables
namespace types_of_static_members {
template <class T> struct A {
  static int i;
  static T t;
  static const int c;
  static int a[2];
};
template <class T> int A<T>::i;
template <class T> T A<T>::t;
template <class T> const int A<T>::c = 1;
template <class T> int A<T>::a[2];
template int A<int>::i;
template int A<int>::t;
template const int A<int>::c;
template int A<int>::a[];
template int A<char>::a[2];
template <class T> struct Unbounded {
  static int a[];
  static int b[][2];
  static const T c[];
};
template <class T> int Unbounded<T>::a[1];
template <class T> int Unbounded<T>::b[1][2];
template <class T> const T Unbounded<T>::c[] = {1};
template <> int Unbounded<int>::a[2];
static_assert(sizeof(Unbounded<int>::a) == 2 * sizeof(int));
template <> int Unbounded<int>::b[3][2];
static_assert(sizeof(Unbounded<int>::b) == 6 * sizeof(int));
template <> const int Unbounded<int>::c[] = {1, 2};
static_assert(sizeof(Unbounded<int>::c) == 2 * sizeof(int));
template <> long Unbounded<char>::a[1];   // expected-error {{redeclaration of 'a' with a different type: 'long[1]' vs 'int[]'}}
template <> int Unbounded<char>::b[1][3]; // expected-error {{redeclaration of 'b' with a different type: 'int[1][3]' vs 'int[][2]'}}
template <> int A<short>::i = 1;
template <> short A<short>::t = 1;
template <> const int A<short>::c = 2;
template <> int A<short>::a[] = {1, 2};
template <> long A<char>::i = 1;  // expected-error {{redeclaration of 'i' with a different type: 'long' vs 'int'}}
template <> int A<char>::t = 1;   // expected-error {{redeclaration of 't' with a different type: 'int' vs 'char'}}
template <> int A<char>::c = 1;   // expected-error {{redeclaration of 'c' with a different type: 'int' vs 'const int'}}
template <> int A<char *>::a[3];  // expected-error {{redeclaration of 'a' with a different type: 'int[3]' vs 'int[2]'}}
#ifdef LAMVIL_ONLY
// clang accepts other types than those of the members.
// CHECK: :[[#@LINE+1]]:{{.*}} error: type 'long' of explicit instantiation of 'i' does not match expected type 'int'
template long A<long>::i;
// CHECK: :[[#@LINE+1]]:{{.*}} error: type 'int' of explicit instantiation of 't' does not match expected type 'long'
template int A<long>::t;
// CHECK: :[[#@LINE+1]]:{{.*}} error: type 'int' of explicit instantiation of 'c' does not match expected type 'const int'
template int A<long>::c;
// CHECK: :[[#@LINE+1]]:{{.*}} error: type 'int[3]' of explicit instantiation of 'a' does not match expected type 'int[2]'
template int A<long>::a[3];
#endif
} // namespace types_of_static_members

// The explicit instantiation of a member is valid if the member is defaulted in its class and deleted.
namespace deleted_members {
struct Plain {};
template <class T> struct InClass {
  T &r;
  InClass() = default;
  InClass &operator=(const InClass &) = default;
  bool operator==(const InClass &) const = default;
};
template InClass<int>::InClass();
template InClass<int> &InClass<int>::operator=(const InClass<int> &);
template bool InClass<int>::operator==(const InClass<int> &) const;
template <class T> struct Compared {
  T m;
  bool operator==(const Compared &) const = default;
};
template bool Compared<Plain>::operator==(const Compared<Plain> &) const;
void assign(InClass<int> &a) { a = a; } // expected-error {{cannot be assigned because its copy assignment operator is implicitly deleted}}
} // namespace deleted_members

// The body of a member with a wrong declaration is not made.
namespace wrong_results {
template <class T> struct S {
  S operator=(const S &) = default; // expected-error {{explicitly-defaulted copy assignment operator must return}}
};
template S<int> S<int>::operator=(const S<int> &);
} // namespace wrong_results
