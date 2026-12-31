// RUN: %S/Inputs/verify.py %s -std=c++17
// Names of templates that do not exist
template <class T> void Foo<T>::Bar(void *aRawPtr) { (void)(aRawPtr); } // expected-error {{no template named 'Foo}}
template <class T> int Foo2<T>::x = 3; // expected-error {{no template named 'Foo2}}
template <class T> struct S {};
template <class T> void S<T>::Bar(int) {} // expected-error {{out-of-line definition of 'Bar' does not match any declaration in 'S<T>}}
template <class T> void S<T>::Un::Bar(int) {} // expected-error {{no member named 'Un' in 'S<T>}}
template <class T> struct Foo3<T>::K {}; // expected-error {{no template named 'Foo3}}
template <class T> Foo5<T>::Foo5() {} // expected-error {{no template named 'Foo5}}
void Foo8::x() {} // expected-error {{use of undeclared identifier 'Foo8}}
void Foo9<int>::x() {} // expected-error {{no template named 'Foo9}}
namespace n {
struct K;
}

// Before C++20 "concept" is a name like others.
int concept;
struct Named { int concept; } named = {concept};
template <class T> concept Always = true; // expected-error {{unknown type name 'concept'}}
