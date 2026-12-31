// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: %S/Inputs/verify.py main.cpp
//--- main.cpp
#include "unread-header.h"
int main() {}
//--- unread-header.h
// Nothing in the file that includes it names any of this.
inline int body() { return undeclared; } // expected-error {{use of undeclared identifier 'undeclared'}}
using Alias = int;
using Alias = long; // expected-error {{redefinition}}
struct Member {
  Foo f(); // expected-error {{unknown type name 'Foo'}}
};
Foo unknown(int); // expected-error {{unknown type name 'Foo'}}
int conflicting(int);
void conflicting(int); // expected-error {{functions that differ only in their return type cannot be overloaded}}
enum E { a, a }; // expected-error {{redefinition of enumerator 'a'}}
struct Redefined {};
struct Redefined {}; // expected-error {{redefinition of 'Redefined'}}
static_assert(sizeof(int) == 1); // expected-error {{static assertion failed}}
inline int variable = undeclared; // expected-error {{use of undeclared identifier 'undeclared'}}
int syntax(int a b); // expected-error {{expected ')'}}
struct SyntaxOfMember {
  int f(int a b); // expected-error {{expected ')'}}
};
struct NoSemicolon {} // expected-error {{expected ';' after struct}}
int after_struct;
struct Semicolon {} semicolon // expected-error {{expected ';'}}
int after;
