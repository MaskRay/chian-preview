// What can be a template, and where.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
struct S {
  template <class T> ~S(); // expected-error {{destructor cannot be declared as a template}}
  template <class T> int a, b; // expected-error {{a template declaration can only declare a single entity}} // expected-error {{non-static data member 'a' cannot be declared as a template}} // expected-error {{non-static data member 'b' cannot be declared as a template}}
  template <class T> void f(), g(), h(); // expected-error {{a template declaration can only declare a single entity}}
  template <class T> typedef T Type; // expected-error {{a typedef cannot be a template}}
  template <class T> void v();
  template <class T> friend void i(T), j(T); // expected-error {{a template declaration can only declare a single entity}}
  template <class T> struct Good {};
  template <class T> enum E {}; // expected-error {{declaration does not declare anything}} // expected-error {{enumeration cannot be a template}}
  template <class T> enum class E2; // expected-error {{declaration does not declare anything}} // expected-error {{enumeration cannot be a template}}
  template <class T> static_assert(true); // expected-error {{a static_assert declaration cannot be a template}}
  template <class T> using S::Good; // expected-error {{cannot template a using declaration}}
  template <class T> int; // expected-error {{declaration does not declare anything}}
  template <class T>; // expected-error {{declaration does not declare anything}}
};
template <class T> typedef int Type; // expected-error {{a typedef cannot be a template}}
template <class T> int one, two; // expected-error {{a template declaration can only declare a single entity}}
template <class T> void f1(T), f2(T); // expected-error {{a template declaration can only declare a single entity}}
template <class T> struct Y {} y; // expected-error {{a type specifier is required for all declarations}} // expected-error {{expected ';' after struct}}
template <> struct Y<int> {} *y2; // expected-error {{a type specifier is required for all declarations}} // expected-error {{expected ';' after struct}}
template <class T> struct { T x; }; // expected-error {{cannot declare a class template with no name}}
template <class T> static int; // expected-error {{declaration does not declare anything}}
template <class T> static_assert(true); // expected-error {{a static_assert declaration cannot be a template}}
namespace n {}
template <class T> using namespace n; // expected-error {{cannot template a using directive}}
template <> int yes<int>; // expected-error {{no variable template matches specialization}}
template <> void f1(int), f2(int); // expected-error {{an explicit template specialization can only declare a single entity}}
template <class T> auto [v, w] = 1; // expected-error {{structured binding declaration cannot be a template}}
template <class T> struct Out { template <class U> void in(U); void not_in(); struct Inner; };
extern "C" {
template <class T> void linkage(); // expected-error {{templates must have C++ linkage}}
template <class T> struct Linkage {}; // expected-error {{templates must have C++ linkage}}
template <class T> int linkage_v = 0; // expected-error {{templates must have C++ linkage}}
template <class T> using LinkageA = T; // expected-error {{templates must have C++ linkage}}
template <class T> concept LinkageC = true;
template <> void f1(long) {} // expected-error {{templates must have C++ linkage}}
template <> struct Y<char> {}; // expected-error {{templates must have C++ linkage}}
extern "C++" { template <class T> void okay(); }
void generic(auto); // expected-error {{templates must have C++ linkage}}
auto lambda = []<class T>(T x) { return x; };
template <class T> template <class U> void Out<T>::in(U) {} // expected-error {{templates must have C++ linkage}}
template <class T> void Out<T>::not_in() {}
template <class T> struct Out<T>::Inner {};
}
extern "C" template <class T> void one_linkage(); // expected-error {{templates must have C++ linkage}}
void local() {
  template <class T> concept C = true; // expected-error {{concept declarations may only appear in global or namespace scope}}
  struct L {
    template <class T> void member(); // expected-error {{templates cannot be declared inside of a local class}}
    template <class T> struct N {}; // expected-error {{templates cannot be declared inside of a local class}}
    void f(auto); // expected-error {{templates cannot be declared inside of a local class}}
    template <class T> friend struct Out; // expected-error {{templates cannot be declared inside of a local class}}
    template <class T> friend void friendly(T); // expected-error {{templates can only be declared in namespace or class scope}}
    int x = [](auto y) { return y; }(1);
  };
  auto l = [](auto x) { struct Q { template <class T> void m(); }; return 1; }; // expected-error {{templates cannot be declared inside of a local class}}
}
struct Later { Later(int); undeclared u; ~Later(); }; // expected-error {{unknown type name 'undeclared'}}
Later::Later() {} // expected-error {{out-of-line definition of 'Later' does not match any declaration}}
