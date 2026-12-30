// Friends that are private members, constrained friends, friends that two instances define, and what a block declares.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
namespace n0 { class X { void f(); }; class Y { friend void X::f(); }; } // expected-error {{friend function 'f' is a private member of 'n0::X'}}
namespace n1 { class X { void f(); public: void f(int); }; class Y { friend void X::f(int); }; }
namespace n2 { class X { void f(); friend class Y; }; class Y { friend void X::f(); }; }
namespace n3 { class X { protected: void f(); }; class Y { friend void X::f(); }; } // expected-error {{friend function 'f' is a protected member of 'n3::X'}}
namespace n5 { class X { void f(); class Y { friend void X::f(); }; }; }
namespace n6 { class X { void f(); class Y; }; class X::Y { friend void X::f(); }; }
namespace n7 { class X { X(); ~X(); operator int(); }; class Y { friend X::X(); friend X::~X(); friend X::operator int(); }; } // expected-error {{friend function 'X' is a private member of 'n7::X'}} // expected-error {{friend function 'operator int' is a private member of 'n7::X'}} // expected-error {{friend function '~X' is a private member of 'n7::X'}}
namespace n8 { class X { template <class T> void f(T); }; class Y { template <class T> friend void X::f(T); }; } // expected-error {{friend function 'f' is a private member of 'n8::X'}}
namespace n9 { class X { template <class T> void f(T); }; class Y { friend void X::f<int>(int); }; } // expected-error {{friend function 'f' is a private member of 'n9::X'}}
namespace n10 { class X { template <class T> void f(T); }; class Y { friend void X::f(int); }; } // expected-error {{friend function 'f' is a private member of 'n10::X'}}
namespace n11 { class X { static void f(); }; class Y { friend void X::f(); }; } // expected-error {{friend function 'f' is a private member of 'n11::X'}}
namespace n12 { class X { class Z; }; class Y { friend class X::Z; }; } // expected-error {{'Z' is a private member of 'n12::X'}}
namespace n13 { class X { class Z {}; }; class Y { friend X::Z; }; } // expected-error {{'Z' is a private member of 'n13::X'}}
namespace n14 { class X { void f(); }; template <class T> class Y { friend void X::f(); }; template class Y<int>; } // expected-error {{friend function 'f' is a private member of 'n14::X'}}
namespace n15 { template <class T> class Y; class X { void f(); friend class Y<int>; }; template <class T> class Y { friend void X::f(); }; template class Y<int>; }
namespace n16 { template <class T> class Y; class X { void f(); friend class Y<int>; }; template <class T> class Y { friend void X::f(); }; template class Y<char>; } // expected-error {{friend function 'f' is a private member of 'n16::X'}}
namespace n17 { template <class T> class X { void f(); }; template <class T> class Y { friend void X<T>::f(); }; template class Y<int>; } // expected-error {{friend function 'f' is a private member of 'n17::X<int>'}}
namespace n18 { template <class T> class Y; template <class T> class X { void f(); friend class Y<T>; }; template <class T> class Y { friend void X<T>::f(); }; template class Y<int>; }
namespace n19 { template <class T> class X { void f(); }; class Y { friend void X<int>::f(); }; } // expected-error {{friend function 'f' is a private member of 'n19::X<int>'}}
namespace n20 { template <class T> class X { void f(); }; class Y { template <class T> friend void X<T>::f(); }; }
namespace n21 { template <class T> class X { void f(); }; class Y { template <class T> friend class X; friend void X<char>::f(); }; } // expected-error {{friend function 'f' is a private member of 'n21::X<char>'}}
namespace n22 { class X { void f(); public: class Y { friend void X::f(); }; }; class Z : X { friend void X::f(); }; } // expected-error {{friend function 'f' is a private member of 'n22::X'}}
namespace n23 { class X { void f(); }; void g() { class Y { friend void X::f(); }; } } // expected-error {{friend function 'f' is a private member of 'n23::X'}}
namespace n24 { template <class T> void f(T); struct A { template <> friend void f<>(int); }; } // expected-error {{cannot declare an explicit specialization in a friend}}
namespace n25 { template <class T> void f(T); struct A { template <> friend void f<>(int) {} }; } // expected-error {{cannot declare an explicit specialization in a friend}}
namespace n26 { template <class T> void f(T); struct A { template <> friend void f(int) {} }; } // expected-error {{cannot declare an explicit specialization in a friend}}
namespace n27 { template <class T> void f(T); struct A { template <> friend void f<int>(int); }; } // expected-error {{cannot declare an explicit specialization in a friend}}
namespace n28 { template <class T> void f(T); template <class U> struct A { template <> friend void f<>(int) {} }; } // expected-error {{cannot declare an explicit specialization in a friend}}
namespace n29 { template <class T> struct S; struct A { template <> friend struct S<int>; }; } // expected-error {{template specialization declaration cannot be a friend}}
namespace n31 { template <class T> struct S { void g(); }; struct A { template <> friend void S<int>::g(); }; }
namespace n32 { template <class T> struct A { friend void f(int) {} }; A<int> a; }
namespace n33 { template <class T> struct A { friend void f(int) {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n34 { template <class T> struct A { friend void f(int) {} }; int a = sizeof(A<int>), b = sizeof(A<char>); } // expected-error {{redefinition of 'f'}}
namespace n35 { template <class T> struct A { friend void f(int) {} }; A<int> *a; A<char> *b; }
namespace n36 { template <class T> struct A { friend void f(T) {} }; A<int> a; A<char> b; }
namespace n37 { template <class T> struct A { friend void f(A) {} }; A<int> a; A<char> b; }
namespace n38 { template <class T> struct A { friend void f(int); }; A<int> a; A<char> b; void f(int) {} }
namespace n39 { void f(int); template <class T> struct A { friend void f(int) {} }; A<int> a; }
namespace n40 { void f(int); template <class T> struct A { friend void f(int) {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n42 { void f(int) {} template <class T> struct A { friend void f(int) {} }; A<int> a; } // expected-error {{redefinition of 'f'}}
namespace n43 { template <class T> struct A { friend inline void f(int) {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n44 { template <class T> struct A { friend void f(int) requires (sizeof(T) == 1) {} }; A<int> a; A<char> b; }
namespace n45 { template <class T> struct A { friend void f(int) requires true {} }; A<int> a; A<char> b; }
namespace n46 { template <class T> struct A { friend void f(int) = delete; }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n47 { template <class T> struct A { template <class U> friend void f(U) {} }; A<int> a; }
namespace n48 { template <class T> struct A { template <class U> friend void f(U) {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n49 { template <class T> struct A { template <class U> friend void f(U, T) {} }; A<int> a; A<char> b; }
namespace n50 { template <class T> struct A { template <class U> friend void f(U) requires (sizeof(T) == 1) {} }; A<int> a; A<char> b; }
namespace n51 { template <class T> struct A { friend void f(A<int>) {} }; A<int> a; A<char> b; } // expected-error {{redefinition of 'f'}}
namespace n52 { template <class T, class U> concept C = true; template <class A> class temp { template <C<temp> T> friend void g(); }; } // expected-error {{friend declaration with a constraint that depends on an enclosing template parameter must be a definition}}
namespace n53 { template <class T, class U> concept C = true; template <class A> class temp { template <C<temp> T> friend void g() {} }; }
namespace n54 { template <class T, class U> concept C = true; template <class A> class temp { template <C<A> T> friend void g(); }; } // expected-error {{friend declaration with a constraint that depends on an enclosing template parameter must be a definition}}
namespace n55 { template <class T, class U> concept C = true; template <class A> class temp { template <C<int> T> friend void g(); }; }
namespace n56 { template <class T, class U> concept C = true; template <class A> class temp { template <class T> requires C<T, A> friend void g(); }; } // expected-error {{friend declaration with a constraint that depends on an enclosing template parameter must be a definition}}
namespace n57 { template <class T, class U> concept C = true; template <class A> class temp { template <class T> friend void g(T) requires C<T, A>; }; } // expected-error {{friend declaration with a constraint that depends on an enclosing template parameter must be a definition}}
namespace n58 { template <class T, class U> concept C = true; template <class A> class temp { template <class T> friend void g(T) requires C<T, int>; }; }
namespace n59 { template <class T, class U> concept C = true; template <class A> class temp { friend void g(C<A> auto); }; } // expected-error {{friend declaration with a constraint that depends on an enclosing template parameter must be a definition}}
namespace n60 { template <class T, class U> concept C = true; template <class A> class temp { template <C<A> T> friend struct Q; }; }
namespace n61 { template <class T, class U> concept C = true; template <class A> class temp { template <class T> friend void g(T, A); }; }
namespace n62 { template <class T, class U> concept C = true; template <class A> class temp { template <class T, A N> friend void g(T); }; }
namespace n63 { namespace N {} void f() { int N(); } } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n64 { namespace N {} void f() { extern int N; } } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n65 { namespace N {} void f() { int N; } }
namespace n66 { struct N {}; void f() { int N(); } }
namespace n67 { struct N {}; void f() { extern int N; } }
namespace n68 { typedef int N; void f() { int N(); } }
namespace n69 { typedef int N; void f() { extern int N; } }
namespace n70 { int N; void f() { int N(); } } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n71 { int N(); void f() { extern int N; } } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n72 { enum { N }; void f() { int N(); } }
namespace n73 { enum N {}; void f() { int N(); } }
namespace n74 { template <class T> void N(T); void f() { int N(); } }
namespace n75 { template <class T> struct N {}; void f() { int N(); } } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n76 { template <class T> int N; void f() { int N(); } } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n77 { template <class T> void N(T); void f() { extern int N; } } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n78 { namespace M { namespace N {} } using namespace M; void f() { int N(); } }
namespace n79 { namespace M { int N; } using M::N; void f() { int N(); } }
namespace n80 { namespace N {} struct S { void f() { int N(); } }; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n81 { namespace N {} namespace Q { void f() { int N(); } } }
namespace n82 { namespace N {} template <class T> void f() { int N(); } } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n86 { void f() { extern int N; } struct N {}; }
namespace n88 { void f() { int N(); } template <class T> void N(T); }
namespace n90 { void f() { int N(int); } void g() { int N(int); int N(char); extern int N(long); } }
namespace n92 { void f() { extern int N; } void g() { extern char N; } } // expected-error {{redeclaration of 'N' with a different type: 'char' vs 'int'}}
namespace n93 { template <class T> struct A { template <class U> static void f(U); }; class B { template <class T> template <class U> requires (sizeof(T) == sizeof(U)) friend void A<T>::f(U); }; }
namespace n94 { template <class T> struct A { template <class U> requires (sizeof(T) == sizeof(U)) static void f(U); }; template <class X> class B { template <class T> template <class U> requires (sizeof(T) == sizeof(U)) friend void A<T>::f(U); }; }
namespace n95 { template <class T> struct X { operator int(); friend void f(int x) { } }; void g() { X<int> a; f(a); X<float> b; f(b); } } // expected-error {{redefinition of 'f'}}
