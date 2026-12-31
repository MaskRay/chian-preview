// The lists of template parameters in front of a declaration belong to the classes in its name
// RUN: %S/Inputs/verify.py %s -std=c++20
#define DECLS \
  template <class T> struct S { void f(); template <class U> void g(); static int v; template <class U> static U w; struct N { void f(); template <class U> void g(); static int v; enum E : int; struct M; }; template <class U> struct K { void f(); template <class V> void g(); static int v; struct M; }; enum E : int; struct O; }; \
  template <> struct S<char> { void f(); template <class U> void g(); static int v; struct N { void f(); struct M; static int v; }; template <class U> struct K { void f(); static int v; }; enum E : int; struct O; }; \
  template <class T> struct S<T *> { void f(); template <class U> void g(); static int v; struct N { void f(); }; template <class U> struct K { void f(); }; enum E : int; struct O; }; \
  struct P { void f(); template <class U> void g(); static int v; struct N; template <class U> struct K { void f(); struct M; }; enum E : int; }; \
  namespace A { void f(); template <class U> void g(); struct N; template <class U> struct K { void f(); struct M; }; extern int v; enum E : int; } \
  typedef S<int> SI; typedef S<char> SC; typedef S<int *> SP; \
  template <class T, class U> struct Two { void f(); struct N; static int v; }; \
  template <int I> struct Num { void f(); struct N; };
namespace n0 { DECLS template <class T> void S<T>::f() {} }
namespace n1 { DECLS template <> void S<int>::f() {} }
namespace n2 { DECLS void S<int>::f() {} } // expected-error {{template specialization requires 'template<>'}}
namespace n3 { DECLS template <class T> void S<int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n3::S<int>' should be empty ('template<>')}}
namespace n4 { DECLS template <class T> void S<int>::f(); } // expected-error {{template parameter list matching the non-templated nested type 'n4::S<int>' should be empty ('template<>')}}
namespace n5 { DECLS template <int I> void S<int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n5::S<int>' should be empty ('template<>')}}
namespace n6 { DECLS template <> void S<char>::f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n7 { DECLS void S<char>::f() {} }
namespace n8 { DECLS template <class T> void S<char>::f() {} } // expected-error {{out-of-line definition of 'f' does not match any declaration in 'n8::S}}
namespace n9 { DECLS template <> template <> void S<int>::f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n10 { DECLS template <> template <> void S<char>::f() {} } // expected-error {{extraneous template parameter list in template specialization}} // expected-error {{no function template matches function template specialization 'f'}}
namespace n11 { DECLS template <class T> template <class U> void S<T>::f() {} } // expected-error {{out-of-line definition of 'f' does not match any declaration in 'n11::S<T>'}}
namespace n12 { DECLS template <> template <class U> void S<int>::f() {} } // expected-error {{out-of-line definition of 'f' does not match any declaration in 'n12::S<int>'}}
namespace n13 { DECLS template <class T> template <> void S<T>::f() {} } // expected-error {{cannot specialize (with 'template<>') a member of an unspecialized template}}
namespace n14 { DECLS template <class T> template <> void S<T *>::f() {} } // expected-error {{cannot specialize (with 'template<>') a member of an unspecialized template}}
namespace n15 { DECLS template <> template <class T> void S<T>::f() {} } // expected-error {{too few template parameters in template redeclaration}}
namespace n16 { DECLS template <class T> void S<T *>::f() {} }
namespace n17 { DECLS template <> void S<int *>::f() {} }
namespace n18 { DECLS template <class T> void S<int *>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n18::S<int *>' should be empty ('template<>')}}
namespace n19 { DECLS template <class T> template <class U> void S<T>::g() {} }
namespace n20 { DECLS template <> template <class U> void S<int>::g() {} }
namespace n21 { DECLS template <> template <> void S<int>::g<int>() {} }
namespace n22 { DECLS template <> template <> void S<int>::g<char *>() {} }
namespace n23 { DECLS template <class T> template <> void S<T>::g<int>() {} } // expected-error {{cannot specialize (with 'template<>') a member of an unspecialized template}}
namespace n24 { DECLS template <> void S<int>::g<int>() {} } // expected-error {{template specialization requires 'template<>'}}
namespace n26 { DECLS template <class U> void S<int>::g() {} } // expected-error {{template parameter list matching the non-templated nested type 'n26::S<int>' should be empty ('template<>')}}
namespace n27 { DECLS template <class T> template <class U> void S<int>::g() {} } // expected-error {{template parameter list matching the non-templated nested type 'n27::S<int>' should be empty ('template<>')}}
namespace n28 { DECLS template <class T> void S<T>::g() {} } // expected-error {{out-of-line definition of 'g' does not match any declaration in 'n28::S<T>'}}
namespace n29 { DECLS template <class T> void S<T>::g<int>() {} } // expected-error {{cannot specialize a member of an unspecialized template}}
namespace n30 { DECLS template <> void S<int>::g() {} } // expected-error {{out-of-line definition of 'g' does not match any declaration in 'n30::S<int>'}}
namespace n31 { DECLS template <> void S<char>::g<int>() {} }
namespace n32 { DECLS template <class U> void S<char>::g() {} }
namespace n33 { DECLS template <> template <class U> void S<char>::g() {} } // expected-error {{extraneous template parameter list in template specialization}}
namespace n34 { DECLS template <> template <> void S<char>::g<int>() {} } // expected-error {{extraneous template parameter list in template specialization}}
namespace n35 { DECLS template <class T> int S<T>::v = 1; }
namespace n36 { DECLS template <> int S<int>::v = 1; }
namespace n37 { DECLS int S<int>::v = 1; } // expected-error {{template specialization requires 'template<>'}}
namespace n38 { DECLS template <class T> int S<int>::v = 1; } // expected-error {{template parameter list matching the non-templated nested type 'n38::S<int>' should be empty ('template<>')}}
namespace n39 { DECLS template <> int S<char>::v = 1; } // expected-error {{extraneous 'template<>' in declaration of variable 'v'}}
namespace n40 { DECLS int S<char>::v = 1; }
namespace n41 { DECLS template <class T> template <class U> int S<T>::v = 1; } // expected-error {{redefinition of 'v' as different kind of symbol}}
namespace n42 { DECLS template <class T> template <> int S<T>::v = 1; } // expected-error {{cannot specialize (with 'template<>') a member of an unspecialized template}}
namespace n43 { DECLS template <class T> template <class U> U S<T>::w = 1; }
namespace n44 { DECLS template <> template <class U> U S<int>::w = 1; }
namespace n45 { DECLS template <> template <> int S<int>::w<int> = 1; }
namespace n46 { DECLS template <class T> template <> int S<T>::w<int> = 1; } // expected-error {{cannot specialize (with 'template<>') a member of an unspecialized template}}
namespace n47 { DECLS template <class T> void S<T>::N::f() {} }
namespace n48 { DECLS template <> void S<int>::N::f() {} }
namespace n49 { DECLS template <> template <> void S<int>::N::f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n50 { DECLS template <class T> void S<int>::N::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n50::S<int>' should be empty ('template<>')}}
namespace n51 { DECLS void S<int>::N::f() {} } // expected-error {{template specialization requires 'template<>'}}
namespace n52 { DECLS template <class T> template <class U> void S<T>::N::f() {} } // expected-error {{out-of-line definition of 'f' does not match any declaration in 'n52::S}}
namespace n53 { DECLS template <class T> template <class U> void S<T>::N::g() {} }
namespace n54 { DECLS template <> template <class U> void S<int>::N::g() {} }
namespace n55 { DECLS template <> template <> void S<int>::N::g<int>() {} }
namespace n56 { DECLS void S<char>::N::f() {} }
namespace n57 { DECLS template <> void S<char>::N::f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n58 { DECLS int S<char>::N::v = 1; }
namespace n59 { DECLS template <> int S<char>::N::v = 1; } // expected-error {{extraneous 'template<>' in declaration of variable 'v'}}
namespace n60 { DECLS struct S<char>::N::M {}; }
namespace n61 { DECLS template <> struct S<char>::N::M {}; } // expected-error {{extraneous 'template<>' in declaration of struct 'M'}} // expected-error {{specialization of member '}}
namespace n62 { DECLS template <class T> template <class U> void S<T>::K<U>::f() {} }
namespace n63 { DECLS template <> template <class U> void S<int>::K<U>::f() {} } // expected-error {{out-of-line definition of 'f' from class 'n63::S<}}
namespace n64 { DECLS template <> template <> void S<int>::K<int>::f() {} }
namespace n65 { DECLS template <class T> template <> void S<T>::K<int>::f() {} } // expected-error {{nested name specifier 'S<T>::K<int>' for declaration does not refer into a class, class template or class template partial specialization}}
namespace n66 { DECLS template <class T> void S<T>::K<int>::f() {} } // expected-error {{nested name specifier 'S<T>::K<int>' for declaration does not refer into a class, class template or class template partial specialization}}
namespace n68 { DECLS template <> void S<int>::K<int>::f() {} } // expected-error {{template specialization requires 'template<>'}}
namespace n69 { DECLS template <class T> template <class U> void S<int>::K<U>::f() {} } // expected-error {{nested name specifier 'S<int>::K<U>' for declaration does not refer into a class, class template or class template partial specialization}}
namespace n70 { DECLS template <class T> template <class U> void S<int>::K<int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n70::S<int>' should be empty ('template<>')}}
namespace n71 { DECLS template <class T> template <class U> void S<T>::K<int>::f() {} } // expected-error {{nested name specifier 'S<T>::K<int>' for declaration does not refer into a class, class template or class template partial specialization}}
namespace n72 { DECLS template <> template <class U> void S<int>::K<int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n72::S<int>::K<int>' should be empty ('template<>')}}
namespace n73 { DECLS template <> template <class U> template <class V> void S<int>::K<U>::g() {} } // expected-error {{out-of-line definition of 'g' from class 'n73::S<}}
namespace n74 { DECLS template <class T> template <class U> template <class V> void S<T>::K<U>::g() {} }
namespace n75 { DECLS template <class T> template <class U> void S<T>::K<U>::g() {} } // expected-error {{out-of-line definition of 'g' does not match any declaration in 'n75::S}}
namespace n76 { DECLS template <> template <> template <> void S<int>::K<int>::g<int>() {} }
namespace n78 { DECLS template <class U> void S<char>::K<U>::f() {} }
namespace n79 { DECLS template <> template <class U> void S<char>::K<U>::f() {} } // expected-error {{too few template parameters in template redeclaration}}
namespace n80 { DECLS template <> void S<char>::K<int>::f() {} }
namespace n81 { DECLS template <> template <> void S<char>::K<int>::f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n82 { DECLS template <class T> int S<T>::N::v = 1; }
namespace n83 { DECLS template <> int S<int>::N::v = 1; }
namespace n84 { DECLS template <class T> int S<int>::N::v = 1; } // expected-error {{template parameter list matching the non-templated nested type 'n84::S<int>' should be empty ('template<>')}}
namespace n85 { DECLS template <class T> struct S<T>::O {}; }
namespace n86 { DECLS template <> struct S<int>::O {}; }
namespace n87 { DECLS struct S<int>::O {}; } // expected-error {{template specialization requires 'template<>'}}
namespace n88 { DECLS template <class T> struct S<int>::O {}; } // expected-error {{template parameter list matching the non-templated nested type 'n88::S<int>' should be empty ('template<>')}}
namespace n89 { DECLS template <class T> struct S<int>::O; } // expected-error {{template parameter list matching the non-templated nested type 'n89::S<int>' should be empty ('template<>')}}
namespace n90 { DECLS template <> struct S<int>::O; }
namespace n91 { DECLS struct S<char>::O {}; }
namespace n92 { DECLS template <> struct S<char>::O {}; } // expected-error {{extraneous 'template<>' in declaration of struct 'O'}} // expected-error {{specialization of member '}}
namespace n93 { DECLS template <class T> struct S<char>::O {}; } // expected-error {{redefinition of 'O' as different kind of symbol}}
namespace n94 { DECLS template <class T> template <class U> struct S<T>::O {}; } // expected-error {{redefinition of 'O' as different kind of symbol}}
namespace n95 { DECLS template <class T> template <> struct S<T>::O {}; } // expected-error {{cannot specialize (with 'template<>') a member of an unspecialized template}}
namespace n96 { DECLS template <> template <> struct S<int>::O {}; } // expected-error {{extraneous 'template<>' in declaration of struct 'O'}}
namespace n97 { DECLS template <> template <class U> struct S<int>::O {}; } // expected-error {{redefinition of 'O' as different kind of symbol}}
namespace n98 { DECLS template <class T> struct S<T *>::O {}; }
namespace n99 { DECLS template <> struct S<int *>::O {}; }
namespace n100 { DECLS template <class T> struct S<int *>::O {}; } // expected-error {{template parameter list matching the non-templated nested type 'n100::S<int *>' should be empty ('template<>')}}
namespace n101 { DECLS template <class T> struct S<T>::N::M {}; }
namespace n102 { DECLS template <> struct S<int>::N::M {}; }
namespace n103 { DECLS template <class T> struct S<int>::N::M {}; } // expected-error {{template parameter list matching the non-templated nested type 'n103::S<int>' should be empty ('template<>')}}
namespace n104 { DECLS template <class T> template <class U> struct S<T>::K<U>::M {}; }
namespace n106 { DECLS template <> template <> struct S<int>::K<int>::M {}; }
namespace n108 { DECLS template <> template <> struct S<int>::K<int> {}; }
namespace n109 { DECLS template <> struct S<int>::K<int> {}; } // expected-error {{template specialization requires 'template<>'}}
namespace n110 { DECLS template <class T> template <> struct S<T>::K<int> {}; } // expected-error {{cannot specialize (with 'template<>') a member of an unspecialized template}}
namespace n111 { DECLS template <class T> struct S<T>::K<int> {}; } // expected-error {{cannot specialize a member of an unspecialized template}}
namespace n112 { DECLS template <class T> template <class U> struct S<T>::K<U *> {}; }
namespace n113 { DECLS template <> template <class U> struct S<int>::K<U *> {}; }
namespace n114 { DECLS template <> template <class U> struct S<int>::K {}; }
namespace n116 { DECLS template <class T> template <class U> struct S<int>::K<U *> {}; } // expected-error {{template parameter list matching the non-templated nested type 'n116::S<int>' should be empty ('template<>')}}
namespace n117 { DECLS template <class U> struct S<int>::K<U *> {}; } // expected-error {{template parameter list matching the non-templated nested type 'n117::S<int>' should be empty ('template<>')}}
namespace n118 { DECLS template <class T> enum S<T>::E : int {}; }
namespace n119 { DECLS template <> enum S<int>::E : int {}; }
namespace n120 { DECLS enum S<char>::E : int {}; }
namespace n121 { DECLS template <> enum S<char>::E : int {}; } // expected-error {{enumeration cannot be a template}}
namespace n122 { DECLS template <class T> enum S<char>::E : int {}; } // expected-error {{enumeration cannot be a template}}
namespace n123 { DECLS template <class T> enum S<int>::E : int {}; } // expected-error {{template parameter list matching the non-templated nested type 'n123::S<int>' should be empty ('template<>')}}
namespace n124 { DECLS template <class T> template <class U> enum S<T>::E : int {}; } // expected-error {{enumeration cannot be a template}}
namespace n125 { DECLS template <> template <> enum S<int>::E : int {}; } // expected-error {{enumeration cannot be a template}}
namespace n126 { DECLS template <class T> enum S<T>::N::E : int {}; }
namespace n127 { DECLS template <class T> enum S<int>::N::E : int {}; } // expected-error {{template parameter list matching the non-templated nested type 'n127::S<int>' should be empty ('template<>')}}
namespace n128 { DECLS template <> enum S<int>::N::E : int {}; }
namespace n129 { DECLS void P::f() {} }
namespace n130 { DECLS template <> void P::f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n131 { DECLS template <class T> void P::f() {} } // expected-error {{out-of-line definition of 'f' does not match any declaration in 'n131::P'}}
namespace n132 { DECLS template <class T> void P::g() {} }
namespace n133 { DECLS template <> void P::g<int>() {} }
namespace n134 { DECLS template <> void P::g() {} } // expected-error {{no function template matches function template specialization 'g'}}
namespace n135 { DECLS template <> template <class U> void P::g() {} } // expected-error {{extraneous template parameter list in template specialization}}
namespace n136 { DECLS template <class T> template <class U> void P::g() {} } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n137 { DECLS template <> template <> void P::g<int>() {} } // expected-error {{extraneous template parameter list in template specialization}}
namespace n138 { DECLS template <class T> template <> void P::g<int>() {} } // expected-error {{cannot specialize (with 'template<>') a member of an unspecialized template}} // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n139 { DECLS void P::g<int>() {} } // expected-error {{template specialization requires 'template<>'}}
namespace n140 { DECLS template <> int P::v = 1; } // expected-error {{extraneous 'template<>' in declaration of variable 'v'}}
namespace n141 { DECLS template <class T> int P::v = 1; } // expected-error {{redefinition of 'v' as different kind of symbol}}
namespace n142 { DECLS int P::v = 1; }
namespace n143 { DECLS template <> struct P::N {}; } // expected-error {{extraneous 'template<>' in declaration of struct 'N'}} // expected-error {{specialization of member '}}
namespace n144 { DECLS template <class T> struct P::N {}; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n145 { DECLS struct P::N {}; }
namespace n146 { DECLS template <> struct P::N; } // expected-error {{extraneous 'template<>' in declaration of struct 'N'}} // expected-error {{forward declaration of struct cannot have a nested name specifier}} // expected-error {{specialization of member '}}
namespace n147 { DECLS template <> enum P::E : int {}; } // expected-error {{enumeration cannot be a template}}
namespace n148 { DECLS template <class T> enum P::E : int {}; } // expected-error {{enumeration cannot be a template}}
namespace n149 { DECLS template <class U> void P::K<U>::f() {} }
namespace n150 { DECLS template <> void P::K<int>::f() {} }
namespace n151 { DECLS template <> template <class U> void P::K<U>::f() {} } // expected-error {{too few template parameters in template redeclaration}}
namespace n153 { DECLS void P::K<int>::f() {} } // expected-error {{template specialization requires 'template<>'}}
namespace n154 { DECLS template <class U> void P::K<int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n154::P::K<int>' should be empty ('template<>')}}
namespace n155 { DECLS template <class U> struct P::K<U>::M {}; }
namespace n156 { DECLS template <class U> struct P::K<int>::M {}; } // expected-error {{template parameter list matching the non-templated nested type 'n156::P::K<int>' should be empty ('template<>')}}
namespace n157 { DECLS template <> void A::f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n158 { DECLS template <class T> void A::f() {} } // expected-error {{out-of-line definition of 'f' does not match any declaration in namespace 'n158::A'}}
namespace n159 { DECLS template <> int A::v = 1; } // expected-error {{extraneous 'template<>' in declaration of variable 'v'}}
namespace n160 { DECLS template <class T> int A::v = 1; } // expected-error {{redefinition of 'v' as different kind of symbol}}
namespace n161 { DECLS template <> struct A::N {}; } // expected-error {{extraneous 'template<>' in declaration of struct 'N'}} // expected-error {{specialization of member '}}
namespace n162 { DECLS template <class T> struct A::N {}; } // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n163 { DECLS template <> enum A::E : int {}; } // expected-error {{enumeration cannot be a template}}
namespace n164 { DECLS template <class U> void A::K<U>::f() {} }
namespace n166 { DECLS template <> template <class U> void A::K<U>::f() {} } // expected-error {{too few template parameters in template redeclaration}}
namespace n167 { DECLS template <> void A::K<int>::f() {} }
namespace n168 { DECLS template <class U> void A::K<int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n168::A::K<int>' should be empty ('template<>')}}
namespace n169 { DECLS template <class T> template <class U> void A::g() {} } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n170 { DECLS template <> template <> void A::g<int>() {} } // expected-error {{extraneous template parameter list in template specialization}}
namespace n171 { DECLS template <> template <class U> void A::g() {} } // expected-error {{extraneous template parameter list in template specialization}}
namespace n172 { DECLS template <> void SI::f() {} }
namespace n173 { DECLS void SI::f() {} } // expected-error {{template specialization requires 'template<>'}}
namespace n174 { DECLS template <class T> void SI::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n174::S<int>' should be empty ('template<>')}}
namespace n175 { DECLS void SC::f() {} }
namespace n176 { DECLS template <> void SC::f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n177 { DECLS template <> void SP::f() {} }
namespace n178 { DECLS template <class T> void Two<T, int>::f() {} } // expected-error {{nested name specifier 'Two<T, int>' for declaration does not refer into a class, class template or class template partial specialization}}
namespace n179 { DECLS template <class T> void Two<int, int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n179::Two<int, int>' should be empty ('template<>')}}
namespace n180 { DECLS template <class T> void Two<T, T>::f() {} } // expected-error {{nested name specifier 'Two<T, T>' for declaration does not refer into a class, class template or class template partial specialization}}
namespace n181 { DECLS template <class T, class U> void Two<T, U>::f() {} }
namespace n182 { DECLS template <class T, class U> void Two<U, T>::f() {} } // expected-error {{nested name specifier 'Two<U, T>' for declaration does not refer into a class, class template or class template partial specialization}}
namespace n183 { DECLS template <class T, class U> void Two<int, int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n183::Two<int, int>' should be empty ('template<>')}}
namespace n184 { DECLS template <class T> int Two<int, int>::v = 1; } // expected-error {{template parameter list matching the non-templated nested type 'n184::Two<int, int>' should be empty ('template<>')}}
namespace n186 { DECLS template <int I> void Num<I>::f() {} }
namespace n188 { DECLS template <class T> void Num<1>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n188::Num<1>' should be empty ('template<>')}}
namespace n189 { DECLS template <int I> void Num<1>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n189::Num<1>' should be empty ('template<>')}}
namespace n190 { DECLS template <int I> struct Num<1>::N {}; } // expected-error {{template parameter list matching the non-templated nested type 'n190::Num<1>' should be empty ('template<>')}}
namespace n192 { DECLS template <class T, class U> void S<T>::f() {} } // expected-error {{too many template parameters in template redeclaration}}
namespace n194 { DECLS template <class T> struct Q { friend void S<T>::f(); }; }
namespace n195 { DECLS template <class T> struct Q { friend void S<int>::f(); }; }
namespace n196 { DECLS template <class T> struct Q { template <class U> friend void S<U>::f(); }; }
namespace n197 { DECLS template <class T> struct Q { template <class U> friend void S<int>::f(); }; } // expected-error {{template parameter list matching the non-templated nested type 'n197::S<int>' should be empty ('template<>')}}
namespace n198 { DECLS template <class T> struct Q { template <class U> friend void S<int>::g(); }; } // expected-error {{template parameter list matching the non-templated nested type 'n198::S<int>' should be empty ('template<>')}}
namespace n199 { DECLS template <class T> struct Q { template <class U> friend struct S<U>::O; }; }
namespace n200 { DECLS template <class T> struct Q { template <class U> friend struct S<int>::O; }; } // expected-error {{template parameter list matching the non-templated nested type 'n200::S<int>' should be empty ('template<>')}}
namespace n201 { DECLS struct Q { template <class U> friend void S<U>::f(); }; }
namespace n202 { DECLS struct Q { template <class U> friend void S<int>::f(); }; } // expected-error {{template parameter list matching the non-templated nested type 'n202::S<int>' should be empty ('template<>')}}
namespace n203 { DECLS struct Q { template <class U> friend void S<int>::g(); }; } // expected-error {{template parameter list matching the non-templated nested type 'n203::S<int>' should be empty ('template<>')}}
namespace n204 { DECLS struct Q { template <class U> friend struct S<int>::O; }; } // expected-error {{template parameter list matching the non-templated nested type 'n204::S<int>' should be empty ('template<>')}}
namespace n205 { DECLS struct Q { template <class U> friend struct S<int>::K; }; } // expected-error {{template parameter list matching the non-templated nested type 'n205::S<int>' should be empty ('template<>')}}
namespace n206 { DECLS struct Q { template <> friend void S<int>::f(); }; }
namespace n207 { DECLS struct Q { friend void S<int>::f(); }; }
namespace n208 { DECLS struct Q { template <class T> void f(); }; template <class T> template <class U> void Q::f() {} } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n209 { DECLS template <class T> void f() {} template <class T> template <class U> void f() {} } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n210 { DECLS template <class T> template <class U> void f() {} } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n211 { DECLS template <> template <class U> void f() {} } // expected-error {{extraneous template parameter list in template specialization}}
namespace n212 { DECLS template <class T> void f(); template <> template <> void f<int>() {} } // expected-error {{extraneous template parameter list in template specialization}}
namespace n213 { DECLS template <class T> void f(); template <class T> template <> void f<int>() {} } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n214 { DECLS template <class T> template <class U> struct X {}; } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n215 { DECLS template <class T> template <class U> int x = 1; } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n216 { DECLS template <class T> struct X; template <> template <> struct X<int> {}; } // expected-error {{extraneous template parameter list in template specialization}}
namespace n217 { DECLS template <class T> struct X; template <class T> template <> struct X<int> {}; } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n218 { DECLS template <class T> struct X; template <class T> template <class U> struct X<U *> {}; } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n219 { DECLS template <class T> int x; template <> template <> int x<int> = 1; } // expected-error {{extraneous template parameter list in template specialization}}
namespace n220 { DECLS template <class T> int x; template <class T> template <> int x<int> = 1; } // expected-error {{extraneous template parameter list in template specialization or out-of-line template definition}}
namespace n221 { DECLS template <class T> template <class U> using X = int; } // expected-error {{extraneous template parameter list in alias template declaration}}
namespace n222 { DECLS template <class T> template <class U> concept X = true; } // expected-error {{extraneous template parameter list in concept definition}}
namespace n223 { DECLS template <> struct X {}; } // expected-error {{extraneous 'template<>' in declaration of struct 'X'}}
namespace n224 { DECLS template <> int x = 1; } // expected-error {{extraneous 'template<>' in declaration of variable 'x'}}
namespace n225 { DECLS template <> void f() {} } // expected-error {{no function template matches function template specialization 'f'}}
namespace n226 { DECLS template <> enum E : int; } // expected-error {{declaration does not declare anything}} // expected-error {{enumeration cannot be a template}}
namespace n227 { DECLS template <> struct X; } // expected-error {{extraneous 'template<>' in declaration of struct 'X'}}
namespace n228 { DECLS void A::f(int) {} } // expected-error {{out-of-line definition of 'f' does not match any declaration in namespace 'n228::A'}}
namespace n229 { DECLS void A::f() {} }
namespace n230 { DECLS template <class U> void A::g(U) {} } // expected-error {{out-of-line definition of 'g' does not match any declaration in namespace 'n230::A'}}
namespace n231 { DECLS template <class U> void A::g() {} }
namespace n232 { DECLS int A::f = 1; } // expected-error {{redefinition of 'f' as different kind of symbol}}
namespace n233 { DECLS template <class T> int S<T>::w = 1; } // expected-error {{redefinition of 'w' as different kind of symbol}}
namespace n234 { DECLS template <class T> template <class U> void S<T>::K<U>::f() const {} } // expected-error {{out-of-line definition of 'f' does not match any declaration in 'n234::S}}
namespace n235 { DECLS template <class T> S<T>::S() {} } // expected-error {{out-of-line definition of 'S}}
namespace n240 { DECLS template <class T> S<int>::operator int() {} } // expected-error {{template parameter list matching the non-templated nested type 'n240::S<int>' should be empty ('template<>')}}
namespace n241 { DECLS template <class... T> struct V { void f(); template <class... U> void g(); }; template <class... T> void V<T...>::f() {} }
namespace n242 { DECLS template <class... T> struct V { void f(); }; template <class T> void V<T>::f() {} } // expected-error {{nested name specifier 'V<T>' for declaration does not refer into a class, class template or class template partial specialization}}
namespace n243 { DECLS template <class... T> struct V { void f(); }; template <class... T> void V<int>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n243::V<int>' should be empty ('template<>')}}
namespace n244 { DECLS template <class... T> struct V { template <class... U> void g(); }; template <class... T> template <class... U> void V<T...>::g() {} }
namespace n245 { DECLS template <class T, T N> struct V { void f(); }; template <class T, T N> void V<T, N>::f() {} }
namespace n247 { DECLS template <template <class> class T> struct V { void f(); }; template <template <class> class T> void V<T>::f() {} }
namespace n249 { DECLS template <template <class> class T> struct V { void f(); }; template <> void V<S>::f() {} }
namespace n250 { DECLS template <template <class> class T> struct V { void f(); }; template <class T> void V<S>::f() {} } // expected-error {{template parameter list matching the non-templated nested type 'n250::V<}}
namespace n251 { DECLS template <class T> concept C = true; template <C T> struct V { void f(); }; template <C T> void V<T>::f() {} }
namespace n253 { DECLS template <class T> concept C = true; template <class T> requires C<T> struct V { void f(); }; template <class T> requires C<T> void V<T>::f() {} }
namespace n254 { DECLS template <class T> struct V { struct I { struct J { void f(); }; }; }; template <class T> void V<T>::I::J::f() {} }
namespace n255 { DECLS template <class T> struct V { struct I { struct J { void f(); }; }; }; template <> void V<int>::I::J::f() {} }
namespace n256 { DECLS template <class T> struct V { struct I { struct J { void f(); }; }; }; template <> struct V<int>::I { void g(); }; void V<int>::I::g() {} }
namespace n257 { DECLS template <class T> struct V { struct I { struct J { void f(); }; }; }; template <> struct V<int>::I { void g(); }; template <> void V<int>::I::g() {} } // expected-error {{no function template matches function template specialization 'g'}}
namespace n258 { DECLS template <class T> struct V { template <class U> struct I { void f(); }; }; template <> template <class U> struct V<int>::I { void g(); }; template <> template <class U> void V<int>::I<U>::g() {} }
namespace n259 { DECLS template <class T> struct V { template <class U> struct I { void f(); }; }; template <> template <class U> struct V<int>::I { void g(); }; template <> template <> void V<int>::I<char>::g() {} }
namespace n260 { DECLS template <class T> struct V { template <class U> struct I { void f(); }; }; template <> template <> struct V<int>::I<char> { void g(); }; void V<int>::I<char>::g() {} }
namespace n262 { DECLS template <class T> struct V { template <class U> struct I; template <class U> struct I<U *> { void f(); }; }; template <class T> template <class U> void V<T>::I<U *>::f() {} }
namespace n264 { DECLS template <class T> struct V { void f(); }; template <class T> using W = V<T>; template <class T> void W<T>::f() {} }
namespace n265 { DECLS template <class T> struct V { void f(auto); }; template <class T> void V<T>::f(auto) {} }
namespace n266 { DECLS template <class T> struct V { void f(auto); }; template <> void V<int>::f(auto) {} }
namespace n267 { DECLS template <class T> struct V { void f(auto); }; template <> template <class U> void V<int>::f(U) {} }
namespace n268 { DECLS struct V { void f(auto); }; void V::f(auto) {} }
namespace n269 { DECLS struct V { void f(auto); }; template <class T> void V::f(T) {} }
namespace n270 { DECLS struct V { template <class T> void f(T, auto); }; template <class T> void V::f(T, auto) {} }
namespace n271 { DECLS struct V { template <class T> void f(T, auto); }; template <class T, class U> void V::f(T, U) {} }
namespace n272 { DECLS template <class T> struct V { struct I; I f(); }; template <class T> typename V<T>::I V<T>::f() {} }
namespace n273 { DECLS template <class T> struct V { friend struct I; template <class U> friend struct V; }; }
namespace n275 { DECLS template <class T> struct V { static T x; }; template <> int V<int>::x = 1; template <> char V<char>::x; }

template <int> void with_args();
struct TypedefWithArgs {
  typedef void with_args<0>(); // expected-error {{typedef name must be an identifier}}
};
namespace flexible_arrays {
struct S {
  int n;
  int a[];
};
struct T {
  S s;
} t = {{1, {2}}}, empty = {{1, {}}}; // expected-error {{initialization of flexible array member is not allowed}}
S ok = {1, {2}}, parenthesized(1, {2}); // expected-error {{initialization of flexible array member is not allowed}}
S temporary = S{1, {2}}; // expected-error {{initialization of flexible array member is not allowed}}
S allocated = *new S{1, {2}}; // expected-error {{initialization of flexible array member is not allowed}}
const S &reference = {1, {2}}; // expected-error {{initialization of flexible array member is not allowed}}
void f() {
  S local = {1, {2}}; // expected-error {{initialization of flexible array member is not allowed}}
}
struct Destroyed {
  ~Destroyed();
};
struct U {
  int i;
  Destroyed d[]; // expected-error {{with non-trivial destruction}}
};
template <class T> struct Elements {
  int n;
  T a[];
};
union Either {
  int i;
  Elements<int> e;
};
struct Inside {
  Either e;
  int i;
};
void clear(Inside *inside, T *t) {
  __builtin_clear_padding(inside); // expected-error {{Inside' has flexible array member}}
  __builtin_clear_padding(t);      // expected-error {{T' has flexible array member}}
}
struct Empty {};
struct Virtual : virtual Empty {};
struct Behind : Virtual {
  int n;
  int a[]; // expected-error {{flexible array member 'a' not allowed in struct which has a virtual base class}}
};
struct Derived : S {}; // expected-error {{S' has a flexible array member}}
template <class X> struct Of : X {}; // expected-error {{T' has a flexible array member}}
Of<Empty> of_empty;
Of<T> of_flexible;
struct Default {
  int n;
  int a[] = {1, 2}; // expected-error {{array bound cannot be deduced from a default member initializer}}
};
template <class X> struct DefaultOf {
  X x = {};
  X a[]{}; // expected-error {{array bound cannot be deduced from a default member initializer}}
};
struct Static {
  static constexpr int a[] = {1, 2};
};
static_assert(sizeof(Static::a) == 2 * sizeof(int), "");
} // namespace flexible_arrays
