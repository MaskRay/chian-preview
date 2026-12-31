// What an index gets of the preprocessor: files, inclusions, what is skipped, the macros that files define and the
// names that mean one. Not those of the command line; of system headers without -print-references=all only files.
// RUN: rm -rf %t && mkdir -p %t/sys && cd %t && cp %s m.c
// RUN: printf '#ifndef G_H\n#define G_H\n#define ONE 1\n#endif\n' > g.h && printf '#define S(x) x\n#ifdef NO\n#endif\n#include "t.h"\nstatic int sys_f(void) { return S(SYS_T); }\n' > sys/s.h && printf '#define SYS_T 4\n' > sys/t.h
// RUN: printf '#define PRE 3\n' > pre.h
// RUN: lamvil -fno-clang -fsyntax-only -print-references -isystem sys -DDEF=2 -include pre.h m.c > out
// RUN: sed '/: file$/d; s/ id [0-9a-f]*$//' out | FileCheck %s --match-full-lines
// One name, one file, one id; a variable of the name has another.
// RUN: grep ': A: ' out | FileCheck %s --check-prefix=ID
#include "g.h"
#include "g.h"
#include <s.h>
#define HDR "g.h"
#include HDR
#define A ONE
#define F(x) x
#define HAS defined(A)
int a = A + F(F(ONE)) + S(ONE) + DEF + PRE;
int F;
#if defined(A) && defined B
#elif defined A
int skipped;
#else
  int skipped;
#endif
#ifdef A
#elifdef ONE
skipped
#endif
#ifndef B
#else
#ifdef A
#endif
#endif
#if 0
#elifndef A
#elifdef ONE
int b;
#endif
int use(void) {
#if HAS
  return A +
#endif
         F(b);
}
#undef A
#undef A
#ifdef A
#endif
#define A 2
#define J(x, ...) /* c */ x##__VA_ARGS__ /* d */
int J(c) = A;
#define CALL(f, ...) f(__VA_ARGS__)
#define SQR(x) ((x) * (x))
#define STR(x) #x
#define CAT(p, q) p##q
#define VAR(n) int n
#define GET(x) (x + d)
#define OUT(y) F(y)
#define GEN(n) struct n { int n##_; }
int d, e;
void call(int, int);
GEN(t);
void args(void) {
  CALL(call, d, F(e));
  VAR(made) = SQR(d);
  const char *s = STR(d);
  made = CAT(ma, de) + GET(e) + OUT(OUT(made));
}
#ifdef ERR
#define ID(x) x
void err(int q) {
  ID(q =
     1)
  return ID(
      nothing);
}
#endif
#define LAST d
int last(void) { return LAST + LAST; }

// CHECK: m.c:10:10: include to m.c:10:14 of g.h
// CHECK-NEXT: m.c:11:10: include to m.c:11:14 of g.h
// CHECK-NEXT: m.c:12:10: include to m.c:12:14 of sys/s.h
// CHECK-NEXT: m.c:14:10: include to m.c:14:12 of g.h
// CHECK-NEXT: m.c:20:1: skipped to m.c:21:1
// CHECK-NEXT: m.c:23:1: skipped to m.c:25:1
// CHECK-NEXT: m.c:27:1: skipped to m.c:29:1
// CHECK-NEXT: m.c:31:1: skipped to m.c:34:1
// CHECK-NEXT: m.c:35:1: skipped to m.c:37:1
// CHECK-NEXT: m.c:48:1: skipped to m.c:49:1
// CHECK-NEXT: m.c:70:1: skipped to m.c:78:1
// CHECK-NEXT: m.c:13:9: HDR: macro definition from m.c:13:9 to m.c:13:13
// CHECK-NEXT: m.c:14:10: HDR -> m.c:13:9
// CHECK-NEXT: m.c:15:9: A: macro definition from m.c:15:9 to m.c:15:11
// What a body names is also where it is written, not only where the macro is used.
// CHECK-NEXT: m.c:15:11: ONE -> g.h:3:9
// CHECK-NEXT: m.c:16:9: F: macro definition from m.c:16:9 to m.c:16:14
// CHECK-NEXT: m.c:17:9: HAS: macro definition from m.c:17:9 to m.c:17:22
// CHECK-NEXT: m.c:17:21: A -> m.c:15:9
// CHECK-NEXT: m.c:18:5: a: variable definition from m.c:18:1 to m.c:18:40
// CHECK-NEXT: m.c:18:9: A -> m.c:15:9
// CHECK-NEXT: m.c:18:13: F -> m.c:16:9
// CHECK-NEXT: m.c:18:15: F -> m.c:16:9
// CHECK-NEXT: m.c:18:17: ONE -> g.h:3:9
// CHECK-NEXT: m.c:18:25: S -> sys/s.h:1:9
// CHECK-NEXT: m.c:18:27: ONE -> g.h:3:9
// CHECK-NEXT: m.c:18:40: PRE -> pre.h:1:9
// CHECK-NEXT: m.c:19:5: F: variable definition from m.c:19:1 to m.c:19:5
// CHECK-NEXT: m.c:20:13: A -> m.c:15:9
// CHECK-NEXT: m.c:21:15: A -> m.c:15:9
// CHECK-NEXT: m.c:22:5: skipped: variable definition from m.c:22:1 to m.c:22:5
// CHECK-NEXT: m.c:26:8: A -> m.c:15:9
// CHECK-NEXT: m.c:36:11: A -> m.c:15:9
// CHECK-NEXT: m.c:37:10: ONE -> g.h:3:9
// CHECK-NEXT: m.c:38:5: b: variable definition from m.c:38:1 to m.c:38:5
// CHECK-NEXT: m.c:40:5: use: function definition from m.c:40:1 to m.c:45:1
// CHECK-NEXT: m.c:41:5: HAS -> m.c:17:9 in m.c:40:5
// CHECK-NEXT: m.c:42:10: A -> m.c:15:9 in m.c:40:5
// CHECK-NEXT: m.c:44:10: F -> m.c:16:9 in m.c:40:5
// CHECK-NEXT: m.c:44:12: b -> m.c:38:5 [read] in m.c:40:5
// CHECK-NEXT: m.c:46:8: A -> m.c:15:9
// CHECK-NEXT: m.c:50:9: A: macro definition from m.c:50:9 to m.c:50:11
// CHECK-NEXT: m.c:51:9: J: macro definition from m.c:51:9 to m.c:51:30
// CHECK-NEXT: m.c:52:5: J -> m.c:51:9
// CHECK-NEXT: m.c:52:7: c: variable definition from m.c:52:1 to m.c:52:12
// CHECK-NEXT: m.c:52:12: A -> m.c:50:9
// CHECK-NEXT: m.c:53:9: CALL: macro definition from m.c:53:9 to m.c:53:35
// CHECK-NEXT: m.c:54:9: SQR: macro definition from m.c:54:9 to m.c:54:26
// CHECK-NEXT: m.c:55:9: STR: macro definition from m.c:55:9 to m.c:55:17
// CHECK-NEXT: m.c:56:9: CAT: macro definition from m.c:56:9 to m.c:56:22
// CHECK-NEXT: m.c:57:9: VAR: macro definition from m.c:57:9 to m.c:57:20
// CHECK-NEXT: m.c:58:9: GET: macro definition from m.c:58:9 to m.c:58:22
// CHECK-NEXT: m.c:58:21: d -> m.c:61:5 [define]
// CHECK-NEXT: m.c:59:9: OUT: macro definition from m.c:59:9 to m.c:59:19
// CHECK-NEXT: m.c:59:16: F -> m.c:16:9
// CHECK-NEXT: m.c:60:9: GEN: macro definition from m.c:60:9 to m.c:60:37
// CHECK-NEXT: m.c:61:5: d: variable definition from m.c:61:1 to m.c:61:5
// CHECK-NEXT: m.c:61:8: e: variable definition from m.c:61:1 to m.c:61:8
// CHECK-NEXT: m.c:62:6: call: function from m.c:62:1 to m.c:62:19
// CHECK-NEXT: m.c:63:1: t_: field definition from m.c:63:1 to m.c:63:1 at 0 in m.c:63:5
// CHECK-NEXT: m.c:63:1: GEN -> m.c:60:9
// CHECK-NEXT: m.c:63:5: t: struct definition from m.c:63:1 to m.c:63:1
// CHECK-NEXT: m.c:64:6: args: function definition from m.c:64:1 to m.c:69:1
// CHECK-NEXT: m.c:65:3: CALL -> m.c:53:9 in m.c:64:6
// CHECK-NEXT: m.c:65:8: call -> m.c:62:6 [call] in m.c:64:6
// CHECK-NEXT: m.c:65:14: d -> m.c:61:5 [read] in m.c:64:6
// CHECK-NEXT: m.c:65:17: F -> m.c:16:9 in m.c:64:6
// CHECK-NEXT: m.c:65:19: e -> m.c:61:8 [read] in m.c:64:6
// CHECK-NEXT: m.c:66:3: VAR -> m.c:57:9 in m.c:64:6
// CHECK-NEXT: m.c:66:7: made: variable definition from m.c:66:3 to m.c:66:15 in m.c:64:6
// CHECK-NEXT: m.c:66:15: SQR -> m.c:54:9 in m.c:64:6
// CHECK-NEXT: m.c:66:19: d -> m.c:61:5 [read] in m.c:64:6
// CHECK-NEXT: m.c:67:15: s: variable definition from m.c:67:3 to m.c:67:19 in m.c:64:6
// CHECK-NEXT: m.c:67:19: STR -> m.c:55:9 in m.c:64:6
// CHECK-NEXT: m.c:68:3: made -> m.c:66:7 [write] in m.c:64:6
// CHECK-NEXT: m.c:68:10: CAT -> m.c:56:9 in m.c:64:6
// CHECK-NEXT: m.c:68:10: made -> m.c:66:7 [read] in m.c:64:6
// CHECK-NEXT: m.c:68:24: GET -> m.c:58:9 in m.c:64:6
// CHECK-NEXT: m.c:68:24: d -> m.c:61:5 [read] in m.c:64:6
// CHECK-NEXT: m.c:68:28: e -> m.c:61:8 [read] in m.c:64:6
// CHECK-NEXT: m.c:68:33: OUT -> m.c:59:9 in m.c:64:6
// CHECK-NEXT: m.c:68:37: OUT -> m.c:59:9 in m.c:64:6
// CHECK-NEXT: m.c:68:41: made -> m.c:66:7 [read] in m.c:64:6
// CHECK-NEXT: m.c:79:9: LAST: macro definition from m.c:79:9 to m.c:79:14
// Once, however often the macro is used.
// CHECK-NEXT: m.c:79:14: d -> m.c:61:5 [define]
// CHECK-NEXT: m.c:80:5: last: function definition from m.c:80:1 to m.c:80:38
// CHECK-NEXT: m.c:80:25: d -> m.c:61:5 [read] in m.c:80:5
// CHECK-NEXT: m.c:80:25: LAST -> m.c:79:9 in m.c:80:5
// CHECK-NEXT: m.c:80:32: d -> m.c:61:5 [read] in m.c:80:5
// CHECK-NEXT: m.c:80:32: LAST -> m.c:79:9 in m.c:80:5
// CHECK-NEXT: pre.h:1:9: PRE: macro definition from pre.h:1:9 to pre.h:1:13
// CHECK-NEXT: g.h:2:9: G_H: macro definition from g.h:2:9 to g.h:2:9
// CHECK-NEXT: g.h:3:9: ONE: macro definition from g.h:3:9 to g.h:3:13
// CHECK-NOT: {{.}}

// ID: m.c:15:9: A: macro definition {{.*}} id [[ID:[0-9a-f]+]]
// ID-NEXT: m.c:50:9: A: macro definition {{.*}} id [[ID]]

// A name in a macro argument is where it is written. Messages have the name of the macro for it: here that of ID, also
// for what is missing behind a token of the argument.
// RUN: not lamvil -fno-clang -fsyntax-only -ferror-limit=0 -DERR -isystem sys -DDEF=2 -include pre.h m.c 2> err
// RUN: not lamvil -fno-clang -fsyntax-only -ferror-limit=0 -DERR -isystem sys -DDEF=2 -include pre.h -print-references m.c > /dev/null 2> err2
// RUN: diff err err2 && FileCheck %s --check-prefix=ERR < err
// ERR: m.c:73:4: error: expected ';' after expression
// ERR-NEXT: m.c:75:10: error: use of undeclared identifier 'nothing'
// RUN: lamvil -fno-clang -fsyntax-only -print-references=all -isystem sys -DDEF=2 -include pre.h m.c | sed 's/ id [0-9a-f]*$//' | grep '^sys/' | FileCheck %s --check-prefix=SYS --match-full-lines
// SYS: sys/s.h:4:10: include to sys/s.h:4:14 of sys/t.h
// SYS-NEXT: sys/s.h:2:1: skipped to sys/s.h:3:1
// SYS-NEXT: sys/s.h:1:9: S: macro definition from sys/s.h:1:9 to sys/s.h:1:14
// SYS-NEXT: sys/s.h:5:12: sys_f: function definition [static] from sys/s.h:5:1 to sys/s.h:5:43
// SYS-NEXT: sys/s.h:5:33: S -> sys/s.h:1:9 in sys/s.h:5:12
// SYS-NEXT: sys/s.h:5:35: SYS_T -> sys/t.h:1:9 in sys/s.h:5:12
// SYS-NEXT: sys/t.h:1:9: SYS_T: macro definition from sys/t.h:1:9 to sys/t.h:1:15
// RUN: grep ': file$' out | FileCheck %s --check-prefix=FILE --match-full-lines
// FILE: m.c: file
// FILE-NEXT: pre.h: file
// FILE-NEXT: g.h: file
// FILE-NEXT: sys/s.h: file
// FILE-NEXT: sys/t.h: file
// FILE-NOT: {{.}}
