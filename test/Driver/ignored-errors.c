// Errors that -Wno-NAME and #pragma GCC diagnostic turn off, each in the lines that are named.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: not lamvil++ -fno-clang -std=c++17 -ferror-limit=0 -fsyntax-only a.cpp 2>&1 | FileCheck a.cpp --implicit-check-not=error:
// RUN: lamvil++ -std=c++17 -E a.cpp -o a.ii
// RUN: not lamvil++ -fno-clang -std=c++17 -ferror-limit=0 -fsyntax-only a.ii 2>&1 | FileCheck a.cpp --implicit-check-not=error:
// RUN: lamvil++ -fno-clang -std=c++17 -Wno-register -Wno-error=narrowing -fsyntax-only options.cpp
// RUN: not lamvil++ -fno-clang -std=c++17 -Wno-everything -Werror=register -Werror=narrowing -ferror-limit=0 -fsyntax-only options.cpp 2>&1 | FileCheck options.cpp
// RUN: not lamvil -fno-clang -ferror-limit=0 -fsyntax-only c.c 2>&1 | FileCheck c.c --implicit-check-not=error:
// RUN: not lamvil -fno-clang -ferror-limit=0 -Wno-incompatible-pointer-types -Werror=incompatible-function-pointer-types -fsyntax-only c.c 2>&1 | FileCheck c.c --check-prefix=FUNCTION --implicit-check-not=error:

//--- push.h
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wregister"
//--- pop.h
#pragma GCC diagnostic pop
//--- uses.h
inline void in_header() { register int i; }
//--- a.cpp
void f1() { register int i; }
// CHECK: a.cpp:1:{{.*}}error: ISO C++17 does not allow 'register'
#include "push.h"
void f2() { register int i; }
#include "uses.h"
void narrows1(int n) { char c{n}; }
// CHECK: a.cpp:6:{{.*}}error: non-constant-expression cannot be narrowed
#pragma clang diagnostic push
#pragma clang diagnostic warning "-Wc++11-narrowing"
#pragma clang diagnostic error "-Wregister"
void narrows2(int n) { char c{n}; register int i; }
// CHECK: a.cpp:11:{{.*}}error: ISO C++17 does not allow 'register'
#pragma clang diagnostic pop
void f3() { register int i; }
#include "pop.h"
void f4() { register int i; }
// CHECK: a.cpp:16:{{.*}}error: ISO C++17 does not allow 'register'
#define QUIET(...) _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic ignored \"-Wnarrowing\"") __VA_ARGS__ _Pragma("GCC diagnostic pop")
QUIET(enum E : char { e = 300 };)
enum F : char { f = 300 };
// CHECK: a.cpp:20:{{.*}}error: enumerator value evaluates to 300
#pragma GCC diagnostic ignored "-Wregister"
#define STRICT(...) _Pragma("GCC diagnostic push") _Pragma("GCC diagnostic error \"-Wregister\"") __VA_ARGS__ _Pragma("GCC diagnostic pop")
STRICT(void f5();)
void f6() { register int i; }
#pragma GCC diagnostic error "-Wregister"
void f7() { register int i; }
// CHECK: a.cpp:27:{{.*}}error: ISO C++17 does not allow 'register'
//--- options.cpp
// CHECK: options.cpp:3:{{.*}}error: ISO C++17 does not allow 'register'
// CHECK: options.cpp:3:{{.*}}error: non-constant-expression cannot be narrowed
void f(int n) { register int i; char c{n}; }
//--- c.c
#pragma GCC diagnostic ignored "-Wimplicit-function-declaration"
#pragma GCC diagnostic ignored "-Wint-conversion"
void f(void) { undeclared(); }
int *g(int i) { return i; }
int *h(long *p) { return p; }
// CHECK: c.c:5:{{.*}}error: incompatible pointer types
int (*k(void (*p)(void)))(void) { return p; }
// CHECK: c.c:7:{{.*}}error: incompatible function pointer types
// FUNCTION: c.c:7:{{.*}}error: incompatible function pointer types
