// The notes for a constraint stay short if each concept is a disjunction that uses the previous one twice.
// RUN: not lamvil++ -fno-clang -std=c++20 -fsyntax-only %s > %t 2>&1
// RUN: FileCheck %s < %t
// RUN: not FileCheck --check-prefix=MANY %s < %t
// CHECK: note: candidate template ignored: constraints not satisfied
// CHECK-NEXT: note: because 'int' does not satisfy 'C18'
// MANY-COUNT-1000: note: because
template <class T> concept C0 = sizeof(T) > 1000;
#define TWICE(N, PREVIOUS) template <class T> concept N = PREVIOUS<T> || PREVIOUS<T *>;
TWICE(C1, C0)
TWICE(C2, C1)
TWICE(C3, C2)
TWICE(C4, C3)
TWICE(C5, C4)
TWICE(C6, C5)
TWICE(C7, C6)
TWICE(C8, C7)
TWICE(C9, C8)
TWICE(C10, C9)
TWICE(C11, C10)
TWICE(C12, C11)
TWICE(C13, C12)
TWICE(C14, C13)
TWICE(C15, C14)
TWICE(C16, C15)
TWICE(C17, C16)
TWICE(C18, C17)
template <C18 T> void f(T);
void g() { f(1); }
