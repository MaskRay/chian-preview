// RUN: %S/Inputs/verify.py %s
// Specifiers that do not fit together
struct S {
  int m;
};
int char a;          // expected-error {{cannot combine with previous 'int' declaration specifier}}
unsigned struct S b; // expected-error {{'struct' cannot be signed or unsigned}}
unsigned _Bool c;    // expected-error {{'_Bool' cannot be signed or unsigned}}
long _Bool d;        // expected-error {{'long _Bool' is invalid}}
_Complex struct S e; // expected-error {{'_Complex struct' is invalid}}
_Atomic(int) int f;  // expected-error {{cannot combine with previous '_Atomic' declaration specifier}}
__typeof__(1) int g; // expected-error {{cannot combine with previous 'typeof' declaration specifier}}
__auto_type int h = 1; // expected-error {{cannot combine with previous '__auto_type' declaration specifier}}
_Complex unsigned i;
int j(int char x) {    // expected-error {{cannot combine with previous 'int' declaration specifier}}
  extern static int y; // expected-error {{cannot combine with previous 'extern' declaration specifier}}
  auto int z = x;
  return b.m + z;
}
int k = int(1); // expected-error {{expected expression}}
