// Classes and enumerations with the name of something else, and enumerations that are declared again
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace n0 { struct S { enum E : int; }; enum S::E : int; } // expected-error {{forward declaration of enum cannot have a nested name specifier}}
namespace n1 { struct S { enum E : int; }; enum S::E : int {}; }
namespace n2 { struct S { enum class E; }; enum class S::E; } // expected-error {{forward declaration of enum cannot have a nested name specifier}}
namespace n3 { struct S { enum class E; }; enum class S::E {}; }
namespace n4 { struct S { enum class E; }; enum S::E {}; } // expected-error {{enumeration previously declared as scoped}}
namespace n5 { struct S { enum E : int; }; enum class S::E : int {}; } // expected-error {{enumeration previously declared as unscoped}}
namespace n6 { struct S { enum E : int; }; enum S::E : long {}; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n7 { struct S { enum E : int; }; enum S::E {}; } // expected-error {{enumeration previously declared with fixed underlying type}}
namespace n8 { struct S { enum E : int; }; enum S::E e; }
namespace n9 { struct S { enum E {}; }; enum S::E; } // expected-error {{forward declaration of enum cannot have a nested name specifier}}
namespace n10 { struct S { enum E : int; }; enum S::E; } // expected-error {{enumeration previously declared with fixed underlying type}} // expected-error {{forward declaration of enum cannot have a nested name specifier}}
namespace n11 { struct S { enum E : int; friend enum S::E; }; }
namespace n13 { template <class T> struct S { enum E : int; }; template <class T> enum S<T>::E : int; } // expected-error {{forward declaration of enum cannot have a nested name specifier}}
namespace n14 { template <class T> struct S { enum E : int; }; template <class T> enum S<T>::E : int {}; }
namespace n15 { template <class T> struct S { enum E : int; }; template <> enum S<int>::E : int; }
namespace n16 { template <class T> struct S { enum E : int; }; template <> enum S<int>::E : int {}; }
namespace n19 { template <class T> struct S { enum E : int; }; template <class U> enum S<U>::E : int {}; }
namespace n22 { template <class T> struct S { enum E : int; }; enum S<int>::E : int {}; } // expected-error {{template specialization requires 'template<>'}}
namespace n23 { template <class T> struct S { struct N { enum E : int; }; }; template <class T> enum S<T>::N::E : int {}; }
namespace n24 { template <class T> struct S { struct N { enum E : int; }; }; template <> enum S<int>::N::E : int {}; }
namespace n26 { template <class T> struct S { template <class U> struct N { enum E : int; }; }; template <class T> template <class U> enum S<T>::N<U>::E : int {}; }
namespace n28 { class D; enum D; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n29 { class D; enum D {}; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n30 { class D; enum D : int; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n31 { class D; enum class D; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n32 { class D; enum D *d; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n33 { class D; void f() { enum D : int; } }
namespace n34 { class D; void f() { enum D *d; } } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n35 { class D; void f() { enum D; } } // expected-error {{ISO C++ forbids forward references to 'enum' types}}
namespace n36 { class D; void f() { enum D {}; } }
namespace n37 { enum D {}; class D; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n38 { enum D {}; class D *d; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n39 { enum D {}; void f() { class D; } }
namespace n40 { enum D {}; void f() { class D *d; } } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n41 { enum D {}; void f() { class D {}; } }
namespace n42 { enum D {}; class D {}; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n43 { enum class D {}; class D *d; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
namespace n44 { enum D; } // expected-error {{ISO C++ forbids forward references to 'enum' types}}
namespace n45 { enum D *d; } // expected-error {{ISO C++ forbids forward references to 'enum' types}}
namespace n46 { void f() { enum D; } } // expected-error {{ISO C++ forbids forward references to 'enum' types}}
namespace n47 { enum; } // expected-error {{expected identifier or '{'}}
namespace n48 { enum : int; } // expected-error {{unnamed enumeration must be a definition}}
namespace n49 { enum class; } // expected-error {{expected identifier or '{'}}
namespace n50 { enum {}; }
namespace n51 { enum : int {}; }
namespace n52 { enum class {}; } // expected-error {{scoped enumeration requires a name}}
namespace n53 { struct S { enum; enum : int; enum {}; }; } // expected-error {{expected identifier or '{'}} // expected-error {{unnamed enumeration must be a definition}}
namespace n54 { typedef int D; enum D; } // expected-error {{definition of type 'D' conflicts with typedef of the same name}}
namespace n55 { typedef int D; enum D : int; } // expected-error {{definition of type 'D' conflicts with typedef of the same name}}
namespace n56 { typedef int D; enum D {}; } // expected-error {{definition of type 'D' conflicts with typedef of the same name}}
namespace n57 { typedef int D; class D; } // expected-error {{definition of type 'D' conflicts with typedef of the same name}}
namespace n58 { typedef int D; class D *d; } // expected-error {{typedef 'D' cannot be referenced with the 'class' specifier}}
namespace n59 { int D; enum D : int; }
namespace n60 { int D; enum D {}; }
namespace n61 { int D; enum D *d; } // expected-error {{ISO C++ forbids forward references to 'enum' types}}
namespace n62 { namespace D {} enum D : int; } // expected-error {{redefinition of 'D' as different kind of symbol}}
namespace n64 { template <class T> struct D; enum D *d; } // expected-error {{template 'D' cannot be referenced with the 'enum' specifier}}
namespace n66 { template <class T> void D(); enum D : int; }
namespace n67 { template <class T> void f() { enum T t; } } // expected-error {{ISO C++ forbids forward references to 'enum' types}} // expected-error {{declaration of 'T' shadows template parameter}}
namespace n68 { template <class T> void f() { class T t; } } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n69 { enum D {}; enum D; }
namespace n70 { enum D : int; enum D; } // expected-error {{enumeration previously declared with fixed underlying type}}
namespace n71 { enum D : int; enum D : int; }
namespace n72 { enum D : int; enum D : long; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n73 { enum D : int; enum D : long {}; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n74 { enum D : int; enum D : const int {}; }
namespace n75 { enum D : int; enum class D; } // expected-error {{enumeration previously declared as unscoped}}
namespace n76 { enum class D; enum D : int; } // expected-error {{enumeration previously declared as scoped}}
namespace n77 { enum class D; enum class D : int; }
namespace n78 { enum class D; enum class D : char; } // expected-error {{enumeration redeclared with different underlying type 'char' (was 'int')}}
namespace n79 { enum class D; enum class D : char {}; } // expected-error {{enumeration redeclared with different underlying type 'char' (was 'int')}}
namespace n80 { enum class D : char; enum class D; } // expected-error {{enumeration redeclared with different underlying type 'int' (was 'char')}}
namespace n81 { enum class D : char; enum class D : char; }
namespace n82 { enum D : int; enum D {}; } // expected-error {{enumeration previously declared with fixed underlying type}}
namespace n83 { enum D {}; enum D : int; } // expected-error {{enumeration previously declared with nonfixed underlying type}}
namespace n84 { enum D : int; enum D : float; } // expected-error {{non-integral type 'float' is an invalid underlying type}}
namespace n85 { enum D {}; void f() { enum D; } } // expected-error {{ISO C++ forbids forward references to 'enum' types}}
namespace n86 { enum D {}; void f() { enum D d; } }
namespace n87 { enum D {}; void f() { enum D : int; enum D d; } }
namespace n88 { enum D : int; void f() { enum D : long; } }
namespace n89 { void f() { enum D : int; enum D : long; } } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n90 { void f() { enum D : int; enum D : long {}; } } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n91 { struct S { enum E : int; enum E : int; }; }
namespace n92 { struct S { enum E : int; enum E : long {}; }; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n93 { struct S { enum E : int; enum E : int {}; }; }
namespace n94 { struct S { enum E {}; class E; }; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n95 { struct S { class E; enum E {}; }; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n96 { struct S { class E; enum E *e; }; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n97 { struct S { class E; }; enum S::E *e; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n98 { struct S { class E; }; enum S::E : int {}; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n99 { struct S { enum E {}; }; class S::E *e; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n100 { struct S { enum E {}; }; class S::E {}; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n101 { struct S { enum E {}; friend class E; }; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n102 { struct S { friend class E; }; enum E {}; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n103 { struct S { friend class E; }; enum E *e; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n104 { struct S { friend enum E; }; } // expected-error {{ISO C++ forbids forward references to 'enum' types}}
namespace n105 { enum E {}; struct S { friend class E; }; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n106 { class E; struct S { friend enum E; }; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n107 { struct S { typedef int T; }; class S::T t; } // expected-error {{typedef 'T' cannot be referenced with the 'class' specifier}}
namespace n108 { struct S { typedef int T; }; enum S::T t; } // expected-error {{typedef 'T' cannot be referenced with the 'enum' specifier}}
namespace n109 { struct S { typedef int T; }; enum S::T : int {}; } // expected-error {{definition of type 'T' conflicts with typedef of the same name}}
namespace n110 { struct S { typedef int T; }; class S::T {}; } // expected-error {{definition of type 'T' conflicts with typedef of the same name}}
namespace n111 { struct S { using T = int; }; class S::T t; } // expected-error {{type alias 'T' cannot be referenced with the 'class' specifier}}
namespace n112 { using T = int; class T t; } // expected-error {{type alias 'T' cannot be referenced with the 'class' specifier}}
namespace n113 { using T = int; class T; } // expected-error {{definition of type 'T' conflicts with type alias of the same name}}
namespace n114 { using T = int; enum T {}; } // expected-error {{definition of type 'T' conflicts with type alias of the same name}}
namespace n115 { using T = int; enum T t; } // expected-error {{type alias 'T' cannot be referenced with the 'enum' specifier}}
namespace n116 { using T = int; struct S { friend class T; }; } // expected-error {{type alias 'T' cannot be referenced with the 'class' specifier}}
namespace n117 { typedef int T; void f() { class T; } }
namespace n118 { typedef int T; void f() { class T {}; } }
namespace n119 { typedef int T; void f() { enum T {}; } }
namespace n120 { typedef int T; void f() { enum T t; } } // expected-error {{typedef 'T' cannot be referenced with the 'enum' specifier}}
namespace n121 { typedef int T; struct S { class T; }; }
namespace n122 { typedef struct A A; struct A {}; struct A a; }
namespace n123 { typedef struct A A; enum A {}; } // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n124 { typedef enum A {} A; class A {}; } // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n125 { typedef enum A {} A; class A *a; } // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n126 { typedef enum A {} A; enum A a; }
namespace n127 { typedef struct {} A; struct A a; } // expected-error {{typedef 'A' cannot be referenced with the 'struct' specifier}}
namespace n128 { typedef enum {} A; enum A a; } // expected-error {{typedef 'A' cannot be referenced with the 'enum' specifier}}
namespace n129 { struct B {}; typedef B A; struct A a; } // expected-error {{typedef 'A' cannot be referenced with the 'struct' specifier}}
namespace n130 { namespace N { struct A; } using N::A; struct A; } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace n131 { namespace N { struct A; } using N::A; struct A {}; } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace n132 { namespace N { struct A; } using N::A; enum A {}; } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace n133 { namespace N { struct A; } using N::A; enum A *a; } // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n134 { namespace N { enum A {}; } using N::A; enum A a; }
namespace n135 { namespace N { enum A {}; } using N::A; enum A {}; } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace n136 { namespace N { enum A {}; } using N::A; class A; } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace n137 { namespace N { enum A {}; } using N::A; class A *a; } // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n138 { namespace N { enum A {}; } using namespace N; class A *a; } // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n139 { namespace N { enum A {}; } using namespace N; class A; }
namespace n140 { namespace N { typedef int A; } using N::A; class A; } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace n141 { namespace N { typedef int A; } using N::A; class A {}; } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace n142 { namespace N { typedef int A; } using N::A; enum A {}; } // expected-error {{declaration conflicts with target of using declaration already in scope}}
namespace n143 { namespace N {} class N; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n144 { namespace N {} class N *n; } // expected-error {{implicit declaration introduced by elaborated type conflicts with a non-class type of the same name}}
namespace n145 { namespace N {} enum N *n; } // expected-error {{implicit declaration introduced by elaborated type conflicts with a non-enum type of the same name}}
namespace n146 { namespace N {} struct S { friend class N; }; } // expected-error {{implicit declaration introduced by elaborated type conflicts with a non-class type of the same name}}
namespace n147 { class N; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n148 { template <class T> struct A; class A; } // expected-error {{redefinition of 'A' as different kind of symbol}}
namespace n149 { template <class T> struct A; class A *a; } // expected-error {{template 'A' cannot be referenced with the 'class' specifier}}
namespace n150 { template <class T> struct A; enum A *a; } // expected-error {{template 'A' cannot be referenced with the 'enum' specifier}}
namespace n151 { template <class T> struct A; void f() { class A; } }
namespace n152 { template <class T> struct A; struct S { friend class A; }; } // expected-error {{template 'A' cannot be referenced with the 'class' specifier}}
namespace n153 { template <class T> struct A { class A *a; }; }
namespace n154 { template <class T> using A = int; class A *a; } // expected-error {{alias template 'A' cannot be referenced with the 'class' specifier}}
namespace n155 { template <class T> using A = int; class A; } // expected-error {{redefinition of 'A' as different kind of symbol}}
namespace n156 { template <template <class> class T> struct S { class T *t; }; } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n157 { template <class T> struct S { class T; }; } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n158 { template <class T> struct S { class T *t; }; } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n159 { template <class T> struct S { class T {}; }; } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n160 { template <class T> struct S { enum T {}; }; } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n161 { template <class T> struct S { enum T : int; }; } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n162 { template <class T> struct S { friend class T; }; } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n163 { template <class T> struct S { friend enum T; }; } // expected-error {{ISO C++ forbids forward references to 'enum' types}} // expected-error {{declaration of 'T' shadows template parameter}}
namespace n164 { template <class T> void f(class T *); } // expected-error {{declaration of 'T' shadows template parameter}}
namespace n165 { template <class T> struct S { typedef int U; class U *u; }; } // expected-error {{typedef 'U' cannot be referenced with the 'class' specifier}}
namespace n166 { template <class T> struct S { typedef typename T::x U; class U *u; }; } // expected-error {{typedef 'U' cannot be referenced with the 'class' specifier}}
namespace n167 { template <class T> struct S { typedef T U; class U *u; }; S<int> s; } // expected-error {{typedef 'U' cannot be referenced with the 'class' specifier}}
namespace n168 { template <class T> struct S { class T::x *u; }; struct X { typedef int x; }; S<X> s; } // expected-error {{typedef 'x' cannot be referenced with the 'class' specifier}}
namespace n169 { template <class T> struct S { class T::x *u; }; struct X { enum x {}; }; S<X> s; } // expected-error {{use of 'x' with tag type that does not match previous declaration}}
namespace n170 { template <class T> struct S { class T::x *u; }; struct X { struct x {}; }; S<X> s; }
namespace n171 { template <class T> struct S { class T::x *u; }; struct X { template <class> struct x {}; }; S<X> s; } // expected-error {{template 'x' cannot be referenced with the 'class' specifier}}
namespace n172 { template <class T> struct S { class T::x *u; }; struct X { union x {}; }; S<X> s; } // expected-error {{use of 'x' with tag type that does not match previous declaration}}
namespace n173 { template <class T> struct S { class T::x *u; }; struct X { }; S<X> s; } // expected-error {{no class named 'x' in 'n173::X'}}
namespace n174 { template <class T> struct S { class T::x *u; }; struct X { int x; }; S<X> s; } // expected-error {{no class named 'x' in 'n174::X'}}
namespace n175 { template <class T> struct S { enum T::x *u; }; struct X { struct x {}; }; S<X> s; } // expected-error {{use of 'x' with tag type that does not match previous declaration}}
namespace n176 { template <class T> struct S { enum T::x *u; }; struct X { typedef int x; }; S<X> s; } // expected-error {{typedef 'x' cannot be referenced with the 'enum' specifier}}
namespace n177 { template <class T> struct S { enum T::x *u; }; struct X { enum x {}; }; S<X> s; }
namespace n178 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; class B<int>::I i; } // expected-error {{typedef 'I' cannot be referenced with the 'class' specifier}}
namespace n179 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; class B<int>::E i; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n180 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; class B<int>::C i; }
namespace n181 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; enum B<int>::C i; } // expected-error {{use of 'C' with tag type that does not match previous declaration}}
namespace n182 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; enum B<int>::E i; }
namespace n183 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; template <class T> struct S { class B<T>::I i; }; }
namespace n184 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; template <class T> struct S { class B<T>::I i; }; S<int> s; } // expected-error {{typedef 'I' cannot be referenced with the 'class' specifier}}
namespace n185 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; template <class T> struct S { class B<T>::E i; }; S<int> s; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
namespace n186 { template <class T> struct B { typedef int I; enum E {}; struct C {}; }; template <class T> struct S { class B<T>::C i; }; S<int> s; }
namespace n187 { template <class T> struct S { enum E : int; }; template <class T> enum S<T>::E : long {}; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n188 { template <class T> struct S { enum E : int; }; template <class T> enum S<T>::E : T {}; enum S<long>::E e; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n189 { template <class T> struct S { enum E : T; }; template <class T> enum S<T>::E : T {}; enum S<long>::E e; }
namespace n190 { template <class T> struct S { enum E : T; }; template <class T> enum S<T>::E : int {}; enum S<long>::E e; } // expected-error {{enumeration redeclared with different underlying type 'int' (was 'long')}}
namespace n191 { template <class T> struct S { enum E : T; }; template <class T> enum S<T>::E : int { a }; auto e = S<long>::a; } // expected-error {{enumeration redeclared with different underlying type 'int' (was 'long')}}
namespace n192 { template <class T> struct S { enum E : T; }; template <> enum S<int>::E : int { a }; auto e = S<int>::a; }
namespace n193 { template <class T> struct S { enum E : T; }; template <> enum S<int>::E : long { a }; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
namespace n194 { template <class T> struct S { enum class E; }; template <> enum class S<int>::E { a }; }
namespace n195 { template <class T> struct S { enum class E; }; template <> enum S<int>::E : int { a }; } // expected-error {{enumeration previously declared as scoped}}
namespace n213 { class N; namespace N { int x; } N *p; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n215 { enum N {}; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n216 { typedef int N; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n217 { int N; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n218 { void N(); namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n219 { template <class T> void N(); namespace N {} }
namespace n220 { template <class T> class N; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n221 { template <class T> using N = T; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n222 { struct S { friend class N; }; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n223 { struct S { friend void N(); }; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n226 { namespace M { class N; } using M::N; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n227 { namespace M { class N; } using namespace M; namespace N {} }
namespace n229 { namespace M { inline namespace I { namespace N {} } namespace N {} } }
namespace n230 { namespace M {} namespace N = M; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n231 { namespace M {} namespace N = M; namespace N { int x; } int y = M::x; } // expected-error {{no member named 'x' in namespace 'n231::M'}} // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n232 { class N; namespace N::M {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n233 { class N; namespace A { namespace N {} } }
namespace n234 { namespace A { class N; } namespace A::N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n235 { class N; inline namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n236 { Unknown N; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}} // expected-error {{unknown type name 'Unknown'}}
namespace n237 { namespace N {} int N; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n238 { namespace N {} void N(); } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n239 { namespace N {} typedef int N; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n240 { namespace N {} class N {}; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n241 { namespace N {} enum N : int; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n243 { namespace N {} using N = int; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n244 { namespace M { int N; } namespace N {} using M::N; }
namespace n245 { namespace M { int N; } using M::N; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n246 { enum A { N }; namespace N {} } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n247 { struct { static int v; } u; } // expected-error {{static data member 'v' not allowed in anonymous struct}}
namespace n248 { typedef class { template <class T> static T v; } U; } // expected-error {{static data member 'v' not allowed in anonymous class}}
namespace n249 { union { struct I { static int v; } i; } u; } // expected-error {{static data member 'v' not allowed in anonymous union}}
namespace n250 { void f() { struct { static int v; } l; } } // expected-error {{static data member 'v' not allowed in anonymous struct}}
namespace n251 { struct { void f() { struct L { static int v; }; } } u; } // expected-error {{static data member 'v' not allowed in local struct 'L'}}
namespace n252 { struct { static int f(); enum { E }; } u; int x = u.E; }
namespace n253 { struct S { enum class E; struct C; }; struct T { enum class S::E { a }; struct S::C {}; }; } // expected-error {{non-friend class member 'E' cannot have a qualified name}} // expected-error {{non-friend class member 'C' cannot have a qualified name}}
namespace n254 { struct T { enum class E; enum class T::E { a }; struct C; struct T::C {}; }; } // expected-error {{extra qualification on member 'E'}} // expected-error {{extra qualification on member 'C'}}
namespace n255 { struct S { enum class E; struct C; }; void f() { enum class S::E { a }; struct S::C {}; } } // expected-error {{definition or redeclaration of 'E' not allowed inside a function}} // expected-error {{definition or redeclaration of 'C' not allowed inside a function}}
namespace n256 { void f() { struct L { enum class E; struct C; }; enum class L::E { a }; struct L::C {}; } }
namespace n257 { void f() { struct L { enum class E; }; auto g = [] { enum class L::E { a }; }; } } // expected-error {{definition or redeclaration of 'E' not allowed inside a function}}
namespace n258 { struct A { template <class> struct B { template <int> struct C {}; }; template <> template <int> struct B<void>::C {}; }; }
namespace n259 { enum class E { a }; struct S { enum class F { b }; friend enum E; friend enum S::F; friend E; }; }
namespace n260 { enum class E { a }; struct S { friend enum class E; }; } // expected-error {{reference to enumeration must use 'enum' not 'enum class'}}
namespace n261 { struct A { enum class E { a }; }; struct S { friend enum struct A::E; }; } // expected-error {{reference to enumeration must use 'enum' not 'enum struct'}}

// In what is read as a type or an expression.
namespace kept_trials {
struct S {};
enum E {};
template <class T> struct A {};
template <class T> void f();
int a = sizeof(union S *);        // expected-error {{use of 'S' with tag type that does not match previous declaration}}
__typeof__(struct E *) b;         // expected-error {{use of 'E' with tag type that does not match previous declaration}}
A<union S> c;                     // expected-error {{use of 'S' with tag type that does not match previous declaration}}
int d = sizeof(enum Unknown1 *);  // expected-error {{ISO C++ forbids forward references to 'enum' types}}
void g() { f<enum Unknown2>(); }  // expected-error {{ISO C++ forbids forward references to 'enum' types}}
int h = sizeof(class S *) + sizeof(enum E) + sizeof(struct New *);
} // namespace kept_trials
