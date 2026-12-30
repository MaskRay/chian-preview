// Specializations and instantiations are in a namespace around the template.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
namespace a {
template <class T> struct A { void f(); static int s; struct In {}; enum E : int; };
template <class T> void A<T>::f() {}
template <class T> int A<T>::s = 0;
template <class T> void f(T) {}
template <class T> int v = 0;
template <class T> void only(T);
inline namespace i { template <class T> struct I {}; template <class T> void g(T) {} template <class T> int w = 0; }
struct S { template <class T> void m(T) {} template <class T> struct N {}; static int k; };
}
template <class T> struct G { void f() {} };
template <class T> void gf(T) {}
template <class T> int gv = 0;
template <> struct a::A<char> {};
template <class T> struct a::A<T *> {};
template <> void a::f(char) {}
template <> int a::v<char> = 1;
template <> struct a::I<char> {};
template <> struct a::i::I<short> {};
template <> void a::A<short>::f() {}
template <> int a::A<short>::s = 1;
template struct a::A<int>;
template struct a::i::I<int>;
template struct a::I<long>;
template void a::f(int);
template int a::v<int>;
template void a::g(int);
template int a::w<int>;
namespace a {
template <> struct I<int *> {};
template struct I<long *>;
template void g(long);
template int w<long>;
template struct S::N<int>;
template void S::m(int);
template struct ::G<int>; // expected-error {{explicit instantiation of 'G' must occur at global scope}}
template struct G<long>; // expected-error {{explicit instantiation of 'G' must occur at global scope}}
template void ::gf(int); // expected-error {{explicit instantiation of 'gf' must occur at global scope}}
template void gf(long); // expected-error {{explicit instantiation of 'gf' must occur at global scope}}
template int ::gv<int>; // expected-error {{explicit instantiation of 'gv<int>' must occur at global scope}}
template int gv<long>; // expected-error {{explicit instantiation of 'gv<long>' must occur at global scope}}
template <> struct ::G<char> {}; // expected-error {{class template specialization of 'G' must occur at global scope}}
template <> struct G<short> {}; // expected-error {{class template specialization of 'G' must occur at global scope}}
template <> void ::gf(char) {} // expected-error {{definition or redeclaration of 'gf' cannot name the global scope}}
template <> void gf(short) {} // expected-error {{no function template matches function template specialization 'gf'}}
template <> int ::gv<char> = 0; // expected-error {{variable template specialization of 'gv' must occur at global scope}}
template <> int gv<short> = 0; // expected-error {{variable template specialization of 'gv' must occur at global scope}}
template <class T> struct ::G<T *> {}; // expected-error {{class template partial specialization of 'G' must occur at global scope}}
template <class T> int ::gv<T *> = 0; // expected-error {{variable template partial specialization of 'gv' must occur at global scope}}
template <> void ::G<unsigned>::f() {} // expected-error {{cannot define or redeclare 'f' here because namespace 'a' does not enclose namespace 'G}}
template void ::G<unsigned char>::f(); // expected-error {{explicit instantiation of 'f' must occur at global scope}}
}
namespace b {
template struct a::A<unsigned>; // expected-error {{explicit instantiation of 'A' not in a namespace enclosing 'a'}}
template void a::f(unsigned); // expected-error {{explicit instantiation of 'f' not in a namespace enclosing 'a'}}
template int a::v<unsigned>; // expected-error {{explicit instantiation of 'v<unsigned int>' not in a namespace enclosing 'a'}}
template void a::A<unsigned long>::f(); // expected-error {{explicit instantiation of 'f' not in a namespace enclosing 'a'}}
template int a::A<unsigned long>::s; // expected-error {{explicit instantiation of 's' not in a namespace enclosing 'a'}}
template struct a::A<unsigned long>::In; // expected-error {{explicit instantiation of 'In' not in a namespace enclosing 'a'}}
template struct a::S::N<unsigned>; // expected-error {{explicit instantiation of 'N' not in a namespace enclosing 'a'}}
template void a::S::m(unsigned); // expected-error {{explicit instantiation of 'm' not in a namespace enclosing 'a'}}
template <> struct a::A<float> {}; // expected-error {{class template specialization of 'A' not in a namespace enclosing 'a'}}
template <class T> struct a::A<T &> {}; // expected-error {{class template partial specialization of 'A' not in a namespace enclosing 'a'}}
template <> void a::f(float) {} // expected-error {{cannot define or redeclare 'f' here because namespace 'b' does not enclose namespace 'a'}}
template <> int a::v<float> = 1; // expected-error {{variable template specialization of 'v' not in a namespace enclosing 'a'}}
template <class T> int a::v<T *> = 1; // expected-error {{variable template partial specialization of 'v' not in a namespace enclosing 'a'}}
template <> void a::A<double>::f() {} // expected-error {{cannot define or redeclare 'f' here because namespace 'b' does not enclose namespace 'A}}
template <> int a::A<double>::s = 1; // expected-error {{cannot define or redeclare 's' here because namespace 'b' does not enclose namespace 'A}}
template <> struct a::A<double>::In {}; // expected-error {{member class specialization of 'In' not in class 'A' or an enclosing namespace}}
template <> struct a::S::N<float> {}; // expected-error {{class template specialization of 'N' not in class 'S' or an enclosing namespace}}
template <> void a::S::m(float) {} // expected-error {{cannot define or redeclare 'm' here because namespace 'b' does not enclose namespace 'S'}}
using a::A;
using a::f;
using a::v;
template struct A<long double>; // expected-error {{explicit instantiation of 'a::A' must occur in namespace 'a'}}
template void f(long double); // expected-error {{explicit instantiation of '}}
template int v<long double>; // expected-error {{explicit instantiation of 'v<long double>' not in a namespace enclosing 'a'}}
template <> struct A<int *> {}; // expected-error {{class template specialization of 'A' not in a namespace enclosing 'a'}}
template <> int v<int *> = 1; // expected-error {{variable template specialization of 'v' not in a namespace enclosing 'a'}}
}
