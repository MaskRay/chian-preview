// -fknown-headers: a header that one compilation has checked without an error is not checked in the next.

// RUN: rm -rf %t && split-file %s %t && cd %t

// The object is the same without the table, with a new one and with a full one.
// RUN: lamvil++ -fno-clang -c main.cpp -o plain.o
// RUN: lamvil++ -fno-clang -fknown-headers=kh -c main.cpp && cmp main.o plain.o
// RUN: lamvil++ -fno-clang -fknown-headers=kh -c main.cpp && cmp main.o plain.o

// An unused function of a header can name a variable of a template, whose initializer every compilation has to run.
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DREGISTERS -c main.cpp -o first.o
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DREGISTERS -c main.cpp -o second.o && cmp first.o second.o
// Nor does a compilation record the header that uses the variable itself.
// RUN: lamvil++ -fno-clang -fknown-headers=used -DREGISTERS -c uses.cpp
// RUN: lamvil++ -fno-clang -fknown-headers=used -DREGISTERS -c main.cpp -o third.o && cmp first.o third.o

// The tokens of a header are in its key, and a compilation with an error adds nothing.
// RUN: not lamvil++ -fno-clang -fknown-headers=kh -DBROKEN -c main.cpp 2>&1 | FileCheck %s --check-prefix=BROKEN
// RUN: not lamvil++ -fno-clang -fknown-headers=kh -DBROKEN -c main.cpp 2>&1 | FileCheck %s --check-prefix=BROKEN
// BROKEN: known.h:{{.*}}: error: no member named 'y' in 'T'

// What the includer declares is not in the key: this shows that the table is used.
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DNEEDS -DDECLARE -c main.cpp
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DNEEDS -c main.cpp
// RUN: not lamvil++ -fno-clang -DNEEDS -c main.cpp 2>&1 | FileCheck %s --check-prefix=NEEDS
// NEEDS: known-needs.h:{{.*}}: error: use of undeclared identifier 'declared_by_includer'

// The key has all that the header reaches by #include, also what a guard kept it from reading.
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DUSES -c main.cpp
// RUN: not lamvil++ -fno-clang -fknown-headers=kh -DUSES -DRENAMED -c main.cpp 2>&1 | FileCheck %s --check-prefix=USES
// USES: known-uses.h:{{.*}}: error: no member named 'x' in 'S'

// Other options, other keys.
// RUN: not lamvil++ -fno-clang -fknown-headers=kh -DNEEDS -Wall -c main.cpp 2>&1 | FileCheck %s --check-prefix=NEEDS

// Without the check of unused code nothing is added.
// RUN: rm kh
// RUN: lamvil++ -fno-clang -fknown-headers=kh -fskip-unused-declarations -DNEEDS -c main.cpp
// RUN: not lamvil++ -fno-clang -fknown-headers=kh -DNEEDS -c main.cpp 2>&1 | FileCheck %s --check-prefix=NEEDS

// A header in a namespace, or under a pragma that holds, is never known.
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DNEEDS -DINSIDE -DDECLARE -c main.cpp
// RUN: not lamvil++ -fno-clang -fknown-headers=kh -DNEEDS -DINSIDE -c main.cpp 2>&1 | FileCheck %s --check-prefix=NEEDS
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DNEEDS -DPACKED -DDECLARE -c main.cpp
// RUN: not lamvil++ -fno-clang -fknown-headers=kh -DNEEDS -DPACKED -c main.cpp 2>&1 | FileCheck %s --check-prefix=NEEDS

// A header with a warning is not checked: the next compilation warns again.
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DWARNS -c main.cpp 2>&1 | FileCheck %s --check-prefix=WARNS
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DWARNS -c main.cpp 2>&1 | FileCheck %s --check-prefix=WARNS
// Nor is one checked for warnings while a pragma turns them off.
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DWARNS -DQUIET -c main.cpp
// RUN: lamvil++ -fno-clang -fknown-headers=kh -DWARNS -c main.cpp 2>&1 | FileCheck %s --check-prefix=WARNS
// WARNS: known-warns.h:{{.*}}: warning: {{.*}} [-Wreturn-type]

//--- main.cpp
#include "known.h"
#ifdef USES
#include "known-base.h"
#include "known-mid.h"
#include "known-uses.h"
#endif
#ifdef DECLARE
int declared_by_includer;
#endif
#ifdef NEEDS
#ifdef INSIDE
namespace n {
int first;
#endif
#ifdef PACKED
#pragma pack(1)
#endif
#include "known-needs.h"
#ifdef INSIDE
}
#endif
#endif
#ifdef REGISTERS
#include "known-registers.h"
#endif
#ifdef WARNS
#ifdef QUIET
#pragma GCC diagnostic ignored "-Wreturn-type"
#endif
#include "known-warns.h"
#endif

int main() { return used(0); }
//--- known.h
#pragma once

struct T { int x; };

inline int unused(T t) {
#ifdef BROKEN
  return t.y;
#else
  return t.x;
#endif
}

inline int used(int x) { return x; }
//--- known-base.h
#pragma once
struct S {
#ifdef RENAMED
  int y;
#else
  int x;
#endif
};
//--- known-mid.h
#pragma once
#include "known-base.h"
//--- known-uses.h
#pragma once
#include "known-mid.h"
inline int uses(S s) { return s.x; }
//--- known-needs.h
// Right only behind a declaration of its includer.
inline int needs() { return declared_by_includer; }
//--- known-registers.h
inline int registrations;
template <class T> struct Registered { static int x; };
template <class T> int Registered<T>::x = ++registrations;
inline void registers() { (void)Registered<int>::x; }
//--- uses.cpp
#include "known-registers.h"
int registered() { return Registered<int>::x; }
//--- known-warns.h
// A warning in a function that nothing uses.
inline int warns(int x) {
  if (x)
    return 1;
}
