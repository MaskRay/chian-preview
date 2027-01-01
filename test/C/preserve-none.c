// RUN: lamvil -fno-clang -std=c17 -fsyntax-only %s
// RUN: not lamvil -fno-clang -std=c17 -fsyntax-only -DBEHIND %s 2>&1 | FileCheck %s --check-prefix=BEHIND
// RUN: not lamvil -fno-clang -std=c17 -fsyntax-only -DPOINTER %s 2>&1 | FileCheck %s --check-prefix=POINTER
// RUN: not lamvil -fno-clang -std=c17 -fsyntax-only -DCALL %s 2>&1 | FileCheck %s --check-prefix=CALL
#define PN __attribute__((preserve_none))
#define HAS_TYPE(E, T) _Static_assert(_Generic(E, T: 1, default: 0), "")

PN int f(int);
int f(int);
PN int old();
int old(int);
typedef int Handler(int);
extern PN Handler handler;
int (PN *const table[])(int) = {f, old, handler};
int plain(int);
HAS_TYPE(f, int (PN *)(int));
HAS_TYPE(old, int (PN *)(int));
HAS_TYPE(handler, int (PN *)(int));
HAS_TYPE(plain, int (*)(int));
HAS_TYPE(1 ? f : old, int (PN *)(int));

#ifdef BEHIND
// BEHIND: error: function declared 'preserve_none' here was previously declared without calling convention
PN int plain(int);
#endif
#ifdef POINTER
// POINTER: error: incompatible function pointer types
int (*p)(int) = f;
#endif
#ifdef CALL
// CALL: error: {{.*}}attribute 'preserve_none' is not supported yet
int g(void) { return f(1); }
#endif
