// With -fexceptions an exception that passes a function of C runs its cleanups, also for the end of a thread.
// RUN: lamvil -fno-clang -verify -fexceptions -O0 %s -o %t0 && %t0 | FileCheck %s
// RUN: lamvil -fno-clang -verify -fexceptions -O2 %s -o %t2 && %t2 | FileCheck %s
// RUN: lamvil -fno-clang -O2 %s -o %t && %t | FileCheck %s --check-prefix=NONE
// RUN: lamvil -fno-clang -fexceptions -O2 -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=SYMBOLS
// SYMBOLS-NOT: __gxx_personality_v0
// SYMBOLS: U __gcc_personality_v0
// SYMBOLS-NOT: __gxx_personality_v0
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unwind.h>
static void gone(int *p) { printf("%d ", *p); }
#define CLEAN __attribute__((cleanup(gone)))
static _Unwind_Reason_Code stop(int version, _Unwind_Action actions, _Unwind_Exception_Class c,
                                struct _Unwind_Exception *e, struct _Unwind_Context *context, void *end) {
  if (actions & _UA_END_OF_STACK)
    printf("end\n"), exit(0);
  return _URC_NO_REASON;
}
static void raise(void) {
  struct _Unwind_Exception *e = calloc(1, sizeof(*e));
  _Unwind_ForcedUnwind(e, stop, 0);
}
static void exitThread(void) { pthread_exit("result"); }
__attribute__((noinline)) static int nested(void (*f)(void), int n) {
  int a CLEAN = n;
  for (int i = 0; i < 2; ++i) {
    int b CLEAN = n + 1 + i;
    if (i) {
      int c CLEAN = ({ int d CLEAN = n + 3; d + 1; });
      f();
    }
  }
  return a;
}
static void *thread(void *n) {
  int before CLEAN = 1;
  pthread_cleanup_push(free, n);
  nested(exitThread, *(int *)n);
  pthread_cleanup_pop(0);
  return 0;
}
int main(void) {
  pthread_t t;
  void *result = 0;
  int *n = malloc(sizeof(int));
  *n = 10;
  pthread_create(&t, 0, thread, n);
  pthread_join(t, &result);
  // CHECK: 11 13 14 12 10 1 result
  // NONE: 11 13 result
  printf("%s\n", (char *)result);
#ifdef __EXCEPTIONS
  // CHECK-NEXT: 21 23 24 22 20 end
  nested(raise, 20);
#endif
}
