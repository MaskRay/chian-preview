// A scalar takes the first value of a list. What is behind it is ignored, but has to be valid.
// RUN: lamvil -fno-clang -std=gnu17 -S %s -o - | FileCheck %s
// RUN: not lamvil -fno-clang -std=gnu17 -ferror-limit=0 -fsyntax-only -DERRORS %s 2>&1 | FileCheck %s --check-prefix=ERR --implicit-check-not=error:
// CHECK-LABEL: first:
// CHECK-NEXT: .long 0xb
int first = {11, {2}};
// CHECK-LABEL: second:
// CHECK-NEXT: .long 0xc
// CHECK-NEXT: .long 0xd
int second[2] = {12, {13, {{}}, 4}};
#ifdef ERRORS
// ERR: :[[#@LINE+1]]:{{.*}} error: initialization of non-aggregate type 'int' with a designated initializer list
int field = {.m = 2};
// ERR: :[[#@LINE+1]]:{{.*}} error: initialization of non-aggregate type 'int' with a designated initializer list
int behind[2] = {1, {5, [1] = 2}};
// ERR: :[[#@LINE+1]]:{{.*}} error: initialization of non-aggregate type '_Complex double' with a designated initializer list
_Complex double complex = {1, .m = 2};
// ERR: :[[#@LINE+1]]:{{.*}} error: use of undeclared identifier 'undeclared'
int name = {1, undeclared};
#endif
