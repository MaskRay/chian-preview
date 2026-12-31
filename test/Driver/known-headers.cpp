// -fknown-headers: a header that one compilation has checked without an error is not checked in the next.

// The object is the same without the table, with a new one and with a full one.
// RUN: rm -f %t.kh
// RUN: lamvil++ -fno-clang -c %s -o %t.plain.o
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -c %s -o %t.o && cmp %t.o %t.plain.o
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -c %s -o %t.o && cmp %t.o %t.plain.o

// The tokens of a header are in its key, and a compilation with an error adds nothing.
// RUN: not lamvil++ -fno-clang -fknown-headers=%t.kh -DBROKEN -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=BROKEN
// RUN: not lamvil++ -fno-clang -fknown-headers=%t.kh -DBROKEN -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=BROKEN
// BROKEN: known.h:{{.*}}: error: no member named 'y' in 'T'

// What the includer declares is not in the key: this shows that the table is used.
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DNEEDS -DDECLARE -c %s -o %t.o
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DNEEDS -c %s -o %t.o
// RUN: not lamvil++ -fno-clang -DNEEDS -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=NEEDS
// NEEDS: known-needs.h:{{.*}}: error: use of undeclared identifier 'declared_by_includer'

// The key has all that the header reaches by #include, also what a guard kept it from reading.
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DUSES -c %s -o %t.o
// RUN: not lamvil++ -fno-clang -fknown-headers=%t.kh -DUSES -DRENAMED -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=USES
// USES: known-uses.h:{{.*}}: error: no member named 'x' in 'S'

// Other options, other keys.
// RUN: not lamvil++ -fno-clang -fknown-headers=%t.kh -DNEEDS -Wall -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=NEEDS

// Without the check of unused code nothing is added.
// RUN: rm %t.kh
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -fskip-unused-declarations -DNEEDS -c %s -o %t.o
// RUN: not lamvil++ -fno-clang -fknown-headers=%t.kh -DNEEDS -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=NEEDS

// A header in a namespace, or under a pragma that holds, is never known.
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DNEEDS -DINSIDE -DDECLARE -c %s -o %t.o
// RUN: not lamvil++ -fno-clang -fknown-headers=%t.kh -DNEEDS -DINSIDE -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=NEEDS
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DNEEDS -DPACKED -DDECLARE -c %s -o %t.o
// RUN: not lamvil++ -fno-clang -fknown-headers=%t.kh -DNEEDS -DPACKED -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=NEEDS

// A header with a warning is not checked: the next compilation warns again.
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DWARNS -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=WARNS
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DWARNS -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=WARNS
// Nor is one checked for warnings while a pragma turns them off.
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DWARNS -DQUIET -c %s -o %t.o
// RUN: lamvil++ -fno-clang -fknown-headers=%t.kh -DWARNS -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=WARNS
// WARNS: known-warns.h:{{.*}}: warning: {{.*}} [-Wreturn-type]

#include "Inputs/known.h"
#ifdef USES
#include "Inputs/known-base.h"
#include "Inputs/known-mid.h"
#include "Inputs/known-uses.h"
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
#include "Inputs/known-needs.h"
#ifdef INSIDE
}
#endif
#endif
#ifdef WARNS
#ifdef QUIET
#pragma GCC diagnostic ignored "-Wreturn-type"
#endif
#include "Inputs/known-warns.h"
#endif

int main() { return used(0); }
