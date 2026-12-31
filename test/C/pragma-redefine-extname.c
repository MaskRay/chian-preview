// RUN: lamvil -fno-clang -std=gnu17 -w -c %s -o %t && nm %t | FileCheck %s
// RUN: lamvil -x c++ -fno-clang -w -c %s -o %t && nm %t | FileCheck --check-prefixes=CHECK,CXX %s
#ifndef __PRAGMA_REDEFINE_EXTNAME
#error
#endif
#ifdef __cplusplus
extern "C" {
#endif
// In front of the declaration and behind it; a tag of that name does not count.
struct before { int i; };
#pragma redefine_extname before before_new
int before(void);
int after(void);
#pragma redefine_extname after after_new
#pragma redefine_extname variable variable_new
int variable;
// A builtin, too.
void *memcpy(void *, const void *, __SIZE_TYPE__);
#pragma redefine_extname memcpy memcpy_new
#pragma redefine_extname defined defined_new
// Neither what is not external nor what has a name for its symbol.
#pragma redefine_extname internal internal_new
static int internal(void) { return before() + after(); }
#pragma redefine_extname labelled labelled_new
int labelled(void) __asm__("label");
#pragma redefine_extname block block_new
// Macros are expanded.
#define MACRO expanded
#define MACRO_NEW expanded_new
int MACRO(void);
#pragma redefine_extname MACRO MACRO_NEW
int use(void *a, void *b, unsigned long n) {
  extern int block(void);
  int defined = 1;
  memcpy(a, b, n);
  return internal() + variable + labelled() + block() + defined + MACRO();
}
int defined(void) { return 1; }
// A use of __builtin_x in front is none of x, whether x is declared or not.
int early(const char *s) { return __builtin_puts(s) + __builtin_printf("%s", s) + __builtin_strcmp(s, s); }
#pragma redefine_extname puts puts_new
int puts(const char *);
int printf(const char *, ...);
int again(const char *s) { return __builtin_printf("%s", s); }
#pragma redefine_extname printf printf_new
int strcmp(const char *, const char *) __asm__("strcmp_new");
int late(const char *s) { return puts(s) + printf("%s", s) + strcmp(s, s); }
#ifdef __cplusplus
}
// Not a name of C.
#pragma redefine_extname mangled mangled_new
int mangled() { return 1; }
#endif
// CHECK-DAG: U after_new
// CHECK-DAG: U before_new
// CHECK-DAG: U block_new
// CHECK-DAG: T defined_new
// CHECK-DAG: U expanded_new
// CHECK-DAG: t {{(_ZL8internalv|internal)$}}
// CHECK-DAG: U label{{$}}
// CHECK-DAG: U memcpy_new
// CHECK-DAG: U printf{{$}}
// CHECK-DAG: U printf_new{{$}}
// CHECK-DAG: U puts{{$}}
// CHECK-DAG: U puts_new{{$}}
// CHECK-DAG: U strcmp{{$}}
// CHECK-DAG: U strcmp_new{{$}}
// CHECK-DAG: B variable_new
// CXX-DAG: T _Z7mangledv
