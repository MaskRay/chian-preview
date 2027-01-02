// Enumerations and structures that are declared again
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=c23
void f0(void) { enum E : int; enum E; } // expected-error {{enumeration previously declared with fixed underlying type}}
void f1(void) { enum E : int; enum E { A }; } // expected-error {{enumeration previously declared with fixed underlying type}}
void f2(void) { enum E { A }; enum E : int; } // expected-error {{enumeration previously declared with nonfixed underlying type}}
void f3(void) { enum E { A }; enum E; }
void f4(void) { enum E; enum E { A }; }
void f5(void) { enum E; enum E *p; }
void f6(void) { enum E : int; enum E : long; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
void f7(void) { enum E : int; enum E : int; }
void f8(void) { enum E : int; enum E : int { A }; enum E : int { A }; }
void f9(void) { enum E : int; enum E : long { A }; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
void f10(void) { enum E : int { A }; enum E : long { A }; } // expected-error {{enumeration redeclared with different underlying type 'long' (was 'int')}}
enum E : int { A }; void f11(void) { enum E : long { A }; }
enum E : int { A }; void f12(void) { enum E; }
enum E : int { A }; void f13(void) { enum E x; }
void f14(void) { enum : int; } // expected-error {{unnamed enumeration must be a definition}}
void f15(void) { enum; } // expected-error {{expected identifier or '{'}}
void f16(void) { enum : int { A }; }
void f17(void) { enum E : float; } // expected-error {{non-integral type 'float' is an invalid underlying type}}
void f18(void) { enum E : float { A }; } // expected-error {{non-integral type 'float' is an invalid underlying type}}
void f19(void) { struct D; enum D; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
void f20(void) { struct D; enum D *d; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
void f21(void) { enum D { A }; struct D; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
void f22(void) { enum D { A }; struct D *d; } // expected-error {{use of 'D' with tag type that does not match previous declaration}}
void f23(void) { typedef int T; enum T; }
void f24(void) { typedef int T; struct T *t; }
void f25(void) { struct S { enum E { A } e; }; enum E x; struct E; } // expected-error {{use of 'E' with tag type that does not match previous declaration}}
void f26(void) { union U; struct U; } // expected-error {{use of 'U' with tag type that does not match previous declaration}}
void f27(void) { union U; struct U *u; } // expected-error {{use of 'U' with tag type that does not match previous declaration}}
void f28(void) { enum Empty {}; } // expected-error {{use of empty enum}}
void f29(void) { enum EmptyFixed : int {}; } // expected-error {{use of empty enum}}
void f30(void) { enum {}; } // expected-error {{use of empty enum}}
// A builtin template of C++.
int __type_pack_element;
