// A volatile object is read if a discarded expression names it, not if it is the result of an assignment or a call.
// RUN: lamvil++ -w -fno-clang -O0 -c -emit-llvm %s -o - | FileCheck %s
extern volatile int v, w, *p;
struct S { volatile int m; } extern s;
extern volatile int S::*mp;
volatile int &call();

// CHECK-LABEL: @_Z4readb(
// CHECK-COUNT-11: load volatile i32
// CHECK-NOT: volatile
void read(bool c) { v; (v); (void)v; *p; p[1]; s.m; s.*mp; 0, v; c ? v : w; ({ v; 0; }); }
// CHECK-LABEL: @_Z5writeb(
// CHECK-NOT: load volatile
void write(bool c) {
  v = 1; (void)(v = 1); *p = 1; s.m = 1; (c ? v : w) = 1; v = 1, w = 2;
  for (v = 1; c; v = 2) ;
}
// One operand does not count, so none is read.
// CHECK-LABEL: @_Z5otherb(
// CHECK-NOT: load volatile
void other(bool c) { c ? v = 1 : w; call(); (void)call(); static_cast<volatile int &>(call()); }
// CHECK-LABEL: @_Z6updatev(
// CHECK-COUNT-8: load volatile i32
// CHECK-NOT: load volatile
void update() { v += 1; ++v; v--; int x = (v = 1); x = ++v; x = --v; x = (v += 1); }
