// override and final where they cannot be, and static_assert as a condition.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A { virtual void foo(); virtual void foo(char); virtual void bar(); int m; }; struct A1 { virtual void one(int); }; template <class T> struct D { virtual void d(T); };
namespace n0 { struct B : A { void foo() override; }; void B::foo() override {} } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n1 { struct B : A { void foo() override; }; void B::foo() final {} } // expected-error {{'final' specifier is not allowed outside a class definition}}
namespace n2 { struct B : A { void foo() override; }; void B::foo() override final {} } // expected-error {{'final' specifier is not allowed outside a class definition}} // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n3 { void f1() override; } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n4 { void f1() final; } // expected-error {{'final' specifier is not allowed outside a class definition}}
namespace n5 { void f1() override {} } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n6 { void f1() override, f2(); } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n7 { void f() { void g() override; } } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n8 { template <class T> void f1() override {} } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n9 { template <class T> struct B : A { void foo() override; }; template <class T> void B<T>::foo() override {} } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n10 { struct B { friend void f() override; }; } // expected-error {{'override' is invalid in friend declarations}}
namespace n11 { struct B { friend void f() final {} }; } // expected-error {{'final' is invalid in friend declarations}}
namespace n12 { struct B { friend void f() final override; }; } // expected-error {{'final' is invalid in friend declarations}} // expected-error {{'override' is invalid in friend declarations}}
namespace n13 { struct B { static void f() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n14 { struct B { static void f() override final; }; } // expected-error {{only virtual member functions can be marked 'final'}} // expected-error {{only virtual member functions can be marked 'override'}}
namespace n15 { struct B { void f() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n16 { struct B { void f() final; }; } // expected-error {{only virtual member functions can be marked 'final'}}
namespace n18 { struct B { template <class T> void f() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n19 { struct B { template <class T> void f(T) override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n20 { struct B { template <class T> void f() final; }; } // expected-error {{only virtual member functions can be marked 'final'}}
namespace n21 { struct B { template <class T> virtual void f() override; }; } // expected-error {{'virtual' cannot be specified on member function templates}} // expected-error {{only virtual member functions can be marked 'override'}}
namespace n22 { template <class U> struct B { template <class T> void f() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n23 { template <class U> struct B { template <class T> void f(U) override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n24 { template <class U> struct B : U { template <class T> void f() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n25 { template <class U> struct B { static void f() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n26 { template <class U> struct B : U { static void f() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n27 { template <class U> struct B : U { void f() override; }; }
namespace n28 { template <class U> struct B { void f() override; }; template struct B<int>; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n29 { template <class U> struct B : D<U> { void d(U) override; }; template struct B<int>; }
namespace n30 { template <class U> struct B : D<U> { void d(int) override; }; template struct B<int>; }
namespace n31 { template <class U> struct B : D<U> { void d(int) override; }; template struct B<char>; } // expected-error {{non-virtual member function marked 'override' hides virtual member function}}
namespace n32 { template <class U> struct B : D<U> { void e(int) override; }; template struct B<char>; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n33 { auto f1() -> int override; } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n34 { auto f1() -> int override { return 1; } } // expected-error {{'override' specifier is not allowed outside a class definition}}
namespace n35 { struct B : A { void foo() override override; }; } // expected-error {{class member already marked 'override'}}
namespace n36 { struct B : A { void foo() final final; }; } // expected-error {{class member already marked 'final'}}
namespace n37 { struct B : A { void foo() final override; void bar() override final; }; }
namespace n38 { struct B : A { void foo(int) override; }; } // expected-error {{non-virtual member function marked 'override' hides virtual member functions}}
namespace n39 { struct B : A { void foo(int) final; }; } // expected-error {{non-virtual member function marked 'final' hides virtual member functions}}
namespace n40 { struct B : A { void bar(int) final; }; } // expected-error {{non-virtual member function marked 'final' hides virtual member function}}
namespace n41 { struct B : A1 { void one() override; }; } // expected-error {{non-virtual member function marked 'override' hides virtual member function}}
namespace n42 { struct B : A1 { int one(int) override; }; } // expected-error {{virtual function 'one' has a different return type ('int') than the function it overrides (which has return type 'void')}}
namespace n43 { struct B1 : A1 {}; struct B : B1 { void one(char) override; }; } // expected-error {{non-virtual member function marked 'override' hides virtual member function}}
namespace n44 { struct B : A, A1 { void one(char) override; void foo(short) final; }; } // expected-error {{non-virtual member function marked 'final' hides virtual member functions}} // expected-error {{non-virtual member function marked 'override' hides virtual member function}}
namespace n45 { struct B : A { virtual void foo(int) override; }; } // expected-error {{'foo' marked 'override' but does not override any member functions}}
namespace n46 { struct B : A { int x override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n47 { struct B : A { int x final; }; } // expected-error {{only virtual member functions can be marked 'final'}}
namespace n48 { struct B : A { static int x final; }; } // expected-error {{only virtual member functions can be marked 'final'}}
namespace n49 { struct B : A { int x final = 1, y; }; } // expected-error {{only virtual member functions can be marked 'final'}}
namespace n50 { struct B : A { int x final override; }; } // expected-error {{only virtual member functions can be marked 'final'}} // expected-error {{only virtual member functions can be marked 'override'}}
namespace n51 { int x override; } // expected-error {{expected ';'}}
namespace n52 { int x final = 1; } // expected-error {{expected ';'}}
namespace n53 { struct B : A { B() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n54 { struct B : A { ~B() override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n55 { struct B : A { virtual ~B() override; }; } // expected-error {{'~B' marked 'override' but does not override any member functions}}
namespace n56 { struct VD { virtual ~VD(); }; struct B : VD { ~B() override; }; }
namespace n57 { struct VD { virtual ~VD(); }; struct B : VD { ~B() override {} }; }
namespace n58 { struct VD { virtual ~VD(); }; struct B : VD { ~B() override = default; }; }
namespace n59 { struct B : A { using T = void() override; }; } // expected-error {{expected ';'}}
namespace n60 { struct B : A { void foo() override = 0; }; }
namespace n61 { struct B : A { void foo() override {} override; }; } // expected-error {{a type specifier is required for all declarations}}
namespace n62 { struct B : A { virtual void foo() override, bar() final; }; }
namespace n63 { struct B final final {}; } // expected-error {{class already marked 'final'}}
namespace n64 { struct B final final final : A {}; } // expected-error 2 {{class already marked 'final'}}
namespace n65 { struct final final {}; }
namespace n66 { struct final final final {}; } // expected-error {{class already marked 'final'}}
namespace n67 { struct final {}; final f; struct override {}; override o; override g(); final h() { return {}; } }
namespace n68 { struct override {}; struct B { override f(); override m; }; struct C { override override(); }; }
namespace n69 { struct B { int override, final; int f() { return override + final; } }; }
namespace n70 { struct B : A { [[deprecated]] void foo [[deprecated]] () override; }; }
namespace n71 { struct B : A { auto foo() -> void override; }; }
namespace n72 { struct B : A { auto foo() -> void override { } }; }
namespace n73 { struct B : A { void foo() const override; }; } // expected-error {{non-virtual member function marked 'override' hides virtual member functions}}
namespace n75 { struct B : A { void foo() noexcept override; }; }
namespace n76 { struct B : A { void foo() throw() override {} }; }
namespace n77 { void f() { for (static_assert(true);;) {} } } // expected-error {{expected expression}}
namespace n78 { void f() { for (_Static_assert(true, "");;) {} } } // expected-error {{expected expression}}
namespace n81 { void f() { while (static_assert(true)) {} } } // expected-error {{expected expression}}
namespace n82 { void f() { int a[1]; for (static_assert(true); int x : a) {} } } // expected-error {{expected expression}}
namespace n83 { void f() { int a[1]; for (static_assert(true); int &x : a) {} for (;;) static_assert(true); } } // expected-error {{expected expression}}
namespace n84 { void f() { static_assert(true); { static_assert(1 == 1, ""); } if (1) static_assert(true); } }
namespace n85 { struct B : A { void foo() override; void foo(int) override; }; } // expected-error {{non-virtual member function marked 'override' hides virtual member function}}
namespace n86 { struct B : A { void foo() override; void foo(char) override; void foo(int) override; }; } // expected-error {{only virtual member functions can be marked 'override'}}
namespace n88 { struct B : A { void foo(int) override; using A::foo; }; } // expected-error {{non-virtual member function marked 'override' hides virtual member functions}}
namespace n89 { struct B1 : A { void foo() override; }; struct B : B1 { void foo(int) override; }; } // expected-error {{non-virtual member function marked 'override' hides virtual member function}}
namespace n90 { struct S { virtual auto f() { return 0; } }; struct T : S { int f(); }; struct U : S { auto f(); }; } // expected-error {{function with deduced return type cannot be virtual}} // expected-error {{virtual function 'f' has a different return type ('auto') than the function it overrides (which has return type 'int')}}
namespace n91 { struct V { virtual auto f(); }; struct W : V { virtual auto f(); }; } // expected-error 2 {{function with deduced return type cannot be virtual}}
namespace n92 { struct B : A { auto foo() { return; } }; } // expected-error {{virtual function 'foo' has a different return type ('auto') than the function it overrides (which has return type 'void')}}
namespace n93 { struct S { virtual decltype(auto) f() { return 0; } virtual auto *g(); virtual operator auto() { return 0; } }; } // expected-error 3 {{function with deduced return type cannot be virtual}}
namespace n94 { template <class T> struct S { virtual auto f(); }; } // expected-error {{function with deduced return type cannot be virtual}}
namespace n95 { struct S { virtual auto f() -> int; virtual auto g() -> auto { return 0; } }; struct T : S { auto f() -> int; }; } // expected-error {{function with deduced return type cannot be virtual}}
