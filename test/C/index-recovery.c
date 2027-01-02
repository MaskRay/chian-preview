// An index goes on behind what lamvil cannot do and behind errors, writes no code and does without the options that
// change code.
// RUN: rm -rf %t && mkdir -p %t && cd %t && cp %s m.c && printf '#if 0\n' > open.h
// RUN: not lamvil -S m.c -o m.o -print-references -MD -mavx512f -fsanitize=address -std=c89 > out 2> err
// RUN: test ! -e m.o && test ! -e m.d
// RUN: sed '/: file$/d; s/ id [0-9a-f]*$//' out | FileCheck %s --match-full-lines
// RUN: FileCheck %s --check-prefix=ERR < err
// Without errors there are dependencies, also if only the code would not be supported.
// RUN: lamvil -c m.c -o m.o -print-references -MD -DOK > out 2> err
// RUN: test ! -e m.o && count 0 < err && grep 'm.o: m.c' m.d

#ifndef OK
#assert x(y)
#error boom
#include "nothing.h"
#define F(x) x
int arity = F(1, 2);
void g(void) { __builtin_va_arg_pack(); }
#if 1 +
int in_bad_if;
#endif
#include "open.h"
#endif
int after;
int mmx(int x) { asm("" : "+y"(x)); return x + after; }

// ERR: warning: m.c: -mavx512f is not supported yet and is left out of the index
// ERR-NEXT: warning: m.c: -fsanitize is not supported yet and is left out of the index
// ERR-NEXT: warning: m.c: -std=c89 is not supported yet and is left out of the index
// ERR-NEXT: m.c:13:1: error: #assert is not supported yet
// ERR-NEXT: m.c:14:1: error: #error boom
// ERR-NEXT: m.c:15:1: error: 'nothing.h' file not found
// ERR-NEXT: m.c:17:13: error: too many arguments for macro F
// ERR-NEXT: m.c:19:8: error: expected a value in a preprocessor condition
// ERR-NEXT: open.h:1:1: error: unterminated conditional directive
// ERR: m.c:18:16: error: '__builtin_va_arg_pack' is not supported yet
// ERR-NOT: error:

// CHECK: m.c:16:9: F: macro definition from m.c:16:9 to m.c:16:14
// CHECK-NEXT: m.c:17:13: F -> m.c:16:9
// CHECK-NEXT: m.c:18:6: g: function definition from m.c:18:1 to m.c:18:41
// CHECK: m.c:24:5: after: variable definition from m.c:24:1 to m.c:24:5
// CHECK-NEXT: m.c:25:5: mmx: function definition from m.c:25:1 to m.c:25:55
// CHECK: m.c:25:48: after -> m.c:24:5 [read] in m.c:25:5
