// CMake makes clang precompile a header, and passes it together with the header, which lamvil reads instead.
// RUN: rm -rf %t && mkdir %t && echo '#define VALUE 0' > %t/a.h && : > %t/a.h.pch && : > %t/b.pch
// RUN: lamvil -fno-clang -Winvalid-pch -Xclang -include-pch -Xclang %t/a.h.pch -Xclang -include -Xclang %t/a.h \
// RUN:   -Xclang -fno-pch-timestamp -MD -MF %t/d -c %s -o %t/a.o
// RUN: FileCheck %s --check-prefix=DEPS < %t/d
// DEPS: precompiled-header.c
// DEPS: a.h{{$}}
// RUN: lamvil -fno-clang -include %t/a.h -include-pch %t/a.h.pch -c %s -o /dev/null
// Without the header nothing says what it has.
// RUN: not lamvil -fno-clang -DVALUE=0 -Xclang -include-pch -Xclang %t/a.h.pch -c %s -o /dev/null 2>&1 | FileCheck %s
// RUN: not lamvil -fno-clang -include %t/a.h -include-pch %t/b.pch -c %s -o /dev/null 2>&1 | FileCheck %s
// CHECK: -include-pch is not supported yet
// RUN: not lamvil -fno-clang -DVALUE=0 -Xclang -other -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=OTHER
// OTHER: -Xclang is not supported yet
int main(void) { return VALUE; }
