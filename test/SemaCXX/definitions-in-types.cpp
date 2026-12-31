// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: %S/Inputs/verify.py main.cpp -std=c++17 -isystem sys
// Definitions of types in type names
//--- main.cpp
int f4(struct S4 { int x; } p); // expected-error {{'S4' cannot be defined in a parameter type}}
struct S5 { int x; } f5(); // expected-error {{'S5' cannot be defined in the result type of a function}}
using U7 = struct S7 { int x; };
void g() {
  try {
  } catch (struct S8 { int x; } e) { // expected-error {{'S8' cannot be defined in a type specifier}}
  }
  for (struct S10 { int x; } s;;) {
  }
  if (struct S11 { operator bool(); } s = {}) { // expected-error {{'S11' cannot be defined in a condition}}
  }
  while (enum E12 { e12 } e = e12) { // expected-error {{'E12' cannot be defined in a condition}}
  }
  (void)(struct S14 *)0;
}
template <struct S18 { int x; } *p> struct W18 {}; // expected-error {{'S18' cannot be defined in a type specifier}}
template <class T> using A21 = struct S21 { int x; }; // expected-error {{'S21' cannot be defined in a type alias template}}
enum E22 { e22 } f22(); // expected-error {{'E22' cannot be defined in the result type of a function}}
struct S23 *f23(struct S24 *);
int f25(int (*)(enum E25 { e25 })); // expected-error {{'E25' cannot be defined in a parameter type}}
int union { int a; }; // expected-error {{cannot combine with previous}}
auto l = [](struct S26 { int x; } p) {}; // expected-error {{'S26' cannot be defined in a parameter type}}
struct C {
  operator struct New *();
};
struct New {};
enum Old {};
struct New *n1 = new struct New {};
int n2 = true ? *new enum Old : Old{};
int n3 = _Generic(*n1, struct New : 1);
enum Fixed : int *n4; // expected-error {{non-defining declaration of enumeration with a fixed underlying type is only permitted as a standalone declaration; missing list of enumerators?}}
int n5 = sizeof(enum Fixed2 : int); // expected-error {{non-defining declaration of enumeration with a fixed underlying type is only permitted as a standalone declaration; missing list of enumerators?}}
enum class Scoped;
enum class Scoped *n6; // expected-error {{reference to enumeration must use 'enum' not 'enum class}}
struct Bits {
  enum Old : int(3); // expected-error {{ISO C++ only allows ':' in member enumeration declaration to introduce a fixed underlying type, not an anonymous bit-field}}
  enum Fixed3 : int;
};
auto f28() -> struct New { return {}; }
#include <sys-enum.h>
SysEnum sys_e = sys_enum_a;
typedef enum UserFixed : int UserFixed; // expected-error {{non-defining declaration of enumeration with a fixed underlying type is only permitted as a standalone declaration; missing list of enumerators?}}
alignas(enum E29 {}) char n7; // expected-error {{'E29' cannot be defined in a type specifier}}
alignas(struct S29 { int x; }) char n8; // expected-error {{'S29' cannot be defined in a type specifier}}
alignas(struct New) char n9;
alignas(enum Old) char n10;
//--- sys/sys-enum.h
typedef enum SysEnum : int SysEnum;
enum SysEnum : int { sys_enum_a = 1 };
