// struct N<int> and other names behind the key of a class.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
struct W<int> {}; // expected-error {{explicit specialization of undeclared template struct 'W'}}
template <class T> struct A {}; template <class T> union B {}; struct S {}; union V {}; typedef int I; struct Q { struct S {}; template <class T> struct A {}; typedef int I; }; enum E {}; template <class T> using L = T; template <class T> void h(T);
namespace n0 { template struct S<int>; } // expected-error {{explicit instantiation of non-template struct 'S'}}
namespace n1 { template union S<int>; } // expected-error {{explicit instantiation of non-template union 'S'}}
namespace n2 { template struct U<int>; } // expected-error {{explicit instantiation of undeclared template struct 'U'}}
namespace n3 { template struct I<int>; } // expected-error {{explicit instantiation of non-template struct 'I'}}
namespace n4 { template struct E<int>; } // expected-error {{explicit instantiation of non-template struct 'E'}}
namespace n5 { template union A<int>; } // expected-error {{explicit instantiation of 'A' must occur at global scope}} // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n6 { template struct B<int>; } // expected-error {{explicit instantiation of 'B' must occur at global scope}} // expected-error {{use of 'B' with tag type that does not match previous declaration}}
namespace n7 { template union Q::A<int>; } // expected-error {{explicit instantiation of 'A' must occur at global scope}} // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n8 { extern template union A<int>; } // expected-error {{explicit instantiation declaration (with 'extern') follows explicit instantiation definition (without 'extern')}} // expected-error {{explicit instantiation of 'A' must occur at global scope}} // expected-error {{use of 'A' with tag type that does not match previous declaration}}
namespace n9 { extern template struct S<int>; } // expected-error {{explicit instantiation of non-template struct 'S'}}
namespace n10 { namespace N { template struct S<int>; } } // expected-error {{explicit instantiation of non-template struct 'S'}}
namespace n12 { struct D { friend struct S<int>; }; } // expected-error {{explicit specialization of non-template struct 'S'}}
namespace n13 { struct D { friend union S<int>; }; } // expected-error {{explicit specialization of non-template union 'S'}}
namespace n14 { struct D { friend struct U<int>; }; } // expected-error {{explicit specialization of undeclared template struct 'U'}}
namespace n15 { struct D { friend struct I<int>; }; } // expected-error {{explicit specialization of non-template struct 'I'}}
namespace n16 { struct D { friend struct E<int>; }; } // expected-error {{explicit specialization of non-template struct 'E'}}
namespace n17 { struct D { friend struct Q::S<int>; }; } // expected-error {{explicit specialization of non-template struct 'S'}}
namespace n18 { template <class T> struct D { friend struct S<T>; }; } // expected-error {{explicit specialization of non-template struct 'S'}}
namespace n19 { template <class T> struct D { friend struct U<T>; }; } // expected-error {{explicit specialization of undeclared template struct 'U'}}
namespace n20 { struct N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n21 { struct N; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n22 { struct N; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n23 { struct N {}; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n24 { struct N {}; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n25 { struct N {}; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n26 { class N {}; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n27 { class N {}; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n28 { class N {}; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n29 { union N {}; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n30 { union N {}; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n31 { union N {}; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n32 { enum N {}; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n33 { enum N {}; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n34 { enum N {}; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n35 { enum class N {}; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n36 { enum class N {}; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n37 { enum class N {}; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n38 { enum N : int; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n39 { enum N : int; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n40 { enum N : int; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n41 { typedef int N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n42 { typedef int N; template struct N<int>; } // expected-error {{definition of type 'N' conflicts with typedef of the same name}} // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n43 { typedef int N; template union N<int>; } // expected-error {{definition of type 'N' conflicts with typedef of the same name}} // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n44 { typedef struct {} N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n45 { typedef struct {} N; template struct N<int>; } // expected-error {{definition of type 'N' conflicts with typedef of the same name}} // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n46 { typedef struct {} N; template union N<int>; } // expected-error {{definition of type 'N' conflicts with typedef of the same name}} // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n47 { typedef struct M N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n48 { typedef struct M N; template struct N<int>; } // expected-error {{definition of type 'N' conflicts with typedef of the same name}} // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n49 { typedef struct M N; template union N<int>; } // expected-error {{definition of type 'N' conflicts with typedef of the same name}} // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n50 { struct M {}; typedef M N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n51 { struct M {}; typedef M N; template struct N<int>; } // expected-error {{definition of type 'N' conflicts with typedef of the same name}} // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n52 { struct M {}; typedef M N; template union N<int>; } // expected-error {{definition of type 'N' conflicts with typedef of the same name}} // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n53 { struct M {}; using N = M; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{type alias 'N' cannot be referenced with the 'struct' specifier}}
namespace n54 { struct M {}; using N = M; template struct N<int>; } // expected-error {{definition of type 'N' conflicts with type alias of the same name}} // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n55 { struct M {}; using N = M; template union N<int>; } // expected-error {{definition of type 'N' conflicts with type alias of the same name}} // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n56 { template <class T> struct N {}; template union N<int>; } // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n57 { template <class T> struct N {}; typedef struct N N; } // expected-error {{template 'N' cannot be referenced with the 'struct' specifier}}
namespace n58 { template <class T> struct N {}; typedef union N N; } // expected-error {{template 'N' cannot be referenced with the 'union' specifier}}
namespace n59 { template <class T> struct N {}; typedef enum N N; } // expected-error {{template 'N' cannot be referenced with the 'enum' specifier}}
namespace n60 { template <class T> struct N {}; using N = struct N; } // expected-error {{template 'N' cannot be referenced with the 'struct' specifier}}
namespace n61 { template <class T> union N {}; template struct N<int>; } // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n62 { template <class T> union N {}; typedef struct N N; } // expected-error {{template 'N' cannot be referenced with the 'struct' specifier}}
namespace n63 { template <class T> using N = T; typedef struct N N; } // expected-error {{alias template 'N' cannot be referenced with the 'struct' specifier}}
namespace n64 { template <class T> using N = T; typedef union N N; } // expected-error {{alias template 'N' cannot be referenced with the 'union' specifier}}
namespace n65 { template <class T> using N = T; typedef enum N N; } // expected-error {{alias template 'N' cannot be referenced with the 'enum' specifier}}
namespace n66 { template <class T> using N = T; using N = struct N; } // expected-error {{alias template 'N' cannot be referenced with the 'struct' specifier}}
namespace n67 { namespace N {} template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}} // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n68 { namespace N {} template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{redefinition of 'N' as different kind of symbol}}
namespace n69 { int N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n70 { int N; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n71 { int N; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n72 { struct N {}; int N; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n73 { struct B { struct N {}; }; using B_ = B; using N = B_::N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{type alias 'N' cannot be referenced with the 'struct' specifier}}
namespace n74 { struct B { struct N {}; }; using B_ = B; using N = B_::N; template struct N<int>; } // expected-error {{definition of type 'N' conflicts with type alias of the same name}} // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n75 { struct B { struct N {}; }; using B_ = B; using N = B_::N; template union N<int>; } // expected-error {{definition of type 'N' conflicts with type alias of the same name}} // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n76 { namespace Q { struct N {}; } using Q::N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n77 { namespace Q { struct N {}; } using Q::N; template struct N<int>; } // expected-error {{declaration conflicts with target of using declaration already in scope}} // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n78 { namespace Q { struct N {}; } using Q::N; template union N<int>; } // expected-error {{declaration conflicts with target of using declaration already in scope}} // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n79 { namespace Q { typedef int N; } using Q::N; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n80 { namespace Q { typedef int N; } using Q::N; template struct N<int>; } // expected-error {{declaration conflicts with target of using declaration already in scope}} // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n81 { namespace Q { typedef int N; } using Q::N; template union N<int>; } // expected-error {{declaration conflicts with target of using declaration already in scope}} // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n82 { namespace Q { union N {}; } using namespace Q; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n83 { namespace Q { union N {}; } using namespace Q; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n84 { namespace Q { union N {}; } using namespace Q; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n85 { namespace Q { enum N {}; } using namespace Q; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n86 { namespace Q { enum N {}; } using namespace Q; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n87 { namespace Q { enum N {}; } using namespace Q; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n88 { struct N *p0; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n89 { struct N *p0; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n90 { struct N *p0; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n91 { enum { N }; struct D { friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n92 { enum { N }; template struct N<int>; } // expected-error {{explicit instantiation of non-template struct 'N'}}
namespace n93 { enum { N }; template union N<int>; } // expected-error {{explicit instantiation of non-template union 'N'}}
namespace n94 { struct C { struct N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n95 { struct C { struct N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n96 { struct C { class N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n97 { struct C { union N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n98 { struct C { enum N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n99 { struct C { enum class N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n100 { struct C { enum N : int; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n101 { struct C { typedef int N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n102 { struct C { typedef struct {} N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n103 { struct C { typedef struct M N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n104 { struct C { struct M {}; typedef M N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n105 { struct C { struct M {}; using N = M; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{type alias 'N' cannot be referenced with the 'struct' specifier}}
namespace n106 { struct C { template <class T> struct N {}; typedef struct N N; }; } // expected-error {{template 'N' cannot be referenced with the 'struct' specifier}}
namespace n107 { struct C { template <class T> struct N {}; typedef union N N; }; } // expected-error {{template 'N' cannot be referenced with the 'union' specifier}}
namespace n108 { struct C { template <class T> union N {}; typedef struct N N; }; } // expected-error {{template 'N' cannot be referenced with the 'struct' specifier}}
namespace n109 { struct C { template <class T> using N = T; typedef struct N N; }; } // expected-error {{alias template 'N' cannot be referenced with the 'struct' specifier}}
namespace n110 { struct C { template <class T> using N = T; typedef union N N; }; } // expected-error {{alias template 'N' cannot be referenced with the 'union' specifier}}
namespace n111 { struct C { int N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n112 { struct C { struct N {}; int N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n113 { struct C { struct N *p0; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n114 { struct C { enum { N }; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n115 { template <class U> struct C { struct N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n116 { template <class U> struct C { struct N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n117 { template <class U> struct C { class N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n118 { template <class U> struct C { union N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n119 { template <class U> struct C { enum N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n120 { template <class U> struct C { enum class N {}; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n121 { template <class U> struct C { enum N : int; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{use of 'N' with tag type that does not match previous declaration}}
namespace n122 { template <class U> struct C { typedef int N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n123 { template <class U> struct C { typedef struct {} N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n124 { template <class U> struct C { typedef struct M N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n125 { template <class U> struct C { struct M {}; typedef M N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{typedef 'N' cannot be referenced with the 'struct' specifier}}
namespace n126 { template <class U> struct C { struct M {}; using N = M; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}} // expected-error {{type alias 'N' cannot be referenced with the 'struct' specifier}}
namespace n127 { template <class U> struct C { template <class T> struct N {}; typedef struct N N; }; } // expected-error {{template 'N' cannot be referenced with the 'struct' specifier}}
namespace n128 { template <class U> struct C { template <class T> struct N {}; typedef union N N; }; } // expected-error {{template 'N' cannot be referenced with the 'union' specifier}}
namespace n129 { template <class U> struct C { template <class T> union N {}; typedef struct N N; }; } // expected-error {{template 'N' cannot be referenced with the 'struct' specifier}}
namespace n130 { template <class U> struct C { template <class T> using N = T; typedef struct N N; }; } // expected-error {{alias template 'N' cannot be referenced with the 'struct' specifier}}
namespace n131 { template <class U> struct C { template <class T> using N = T; typedef union N N; }; } // expected-error {{alias template 'N' cannot be referenced with the 'union' specifier}}
namespace n132 { template <class U> struct C { int N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n133 { template <class U> struct C { struct N {}; int N; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n134 { template <class U> struct C { struct N *p0; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
namespace n135 { template <class U> struct C { enum { N }; friend struct N<int>; }; } // expected-error {{explicit specialization of non-template struct 'N'}}
