// gdb shows inlined calls, arguments and variables as with clang. At -O2 a value may be lost, but not wrong.
// REQUIRES: gdb
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: lamvil -fno-clang -g -O0 a.c -o O0 && %gdb -x commands O0 | FileCheck %s --check-prefixes=CHECK,O0
// RUN: lamvil -fno-clang -g -O2 a.c -o O2 && %gdb -x commands O2 | FileCheck %s --check-prefixes=CHECK,O2

// CHECK:      #0 stop (where=1) at a.c:8
// CHECK-NEXT: #1 scale (value=3, factor=10) at a.c:12
// CHECK-NEXT: #2 both (p={x = 3, y = 4}, factor=10) at a.c:17
// CHECK-NEXT: #3 outer (p={{.*}}, factor=10, ratio=2.5) at a.c:32
// CHECK-NEXT: #4 main () at a.c:41
// CHECK:      stop(1);
// O0-NEXT:    scaled = 30
// O2-NEXT:    scaled = {{30$|<optimized out>}}

// CHECK:      #0 stop (where=1) at a.c:8
// O0-NEXT:    #1 scale (value=4, factor=11) at a.c:12
// O2-NEXT:    #1 scale (value={{4|<optimized out>}}, factor={{11|<optimized out>}}) at a.c:12
// CHECK-NEXT: #2 both (p={x = 3, y = 4}, factor=10) at a.c:18
// CHECK-NEXT: #3 outer (p={{.*}}, factor=10, ratio=2.5) at a.c:32
// CHECK:      stop(1);
// O0-NEXT:    scaled = 44
// O2-NEXT:    scaled = {{44$|<optimized out>}}

// CHECK:      #0 stop (where=2) at a.c:8
// CHECK-NEXT: #1 sum (values={{.*}}, count=3) at a.c:26
// CHECK-NEXT: #2 outer (p={{.*}}, factor=10, ratio=2.5) at a.c:34
// CHECK:      i = 0
// CHECK-NEXT: total = 95
// CHECK:      i = 1
// CHECK-NEXT: total = 105
// CHECK:      i = 2
// CHECK-NEXT: total = 108

// CHECK:      #0 stop (where=3) at a.c:8
// CHECK-NEXT: #1 outer (p={{.*}}, factor=10, ratio=2.5) at a.c:35
// O0:         area = 95
// O2:         area = {{95$|<optimized out>}}
// CHECK-NEXT: values = {95, 10, 3}
// O0-NEXT:    total = 108
// O2-NEXT:    total = {{108$|<optimized out>}}
// CHECK:      exited normally

//--- commands
set print frame-arguments all
set print address off
break stop
commands
silent
backtrace
up
info locals
continue
end
run

//--- a.c
#define NOINLINE __attribute__((noinline))
volatile int sink;

struct point {
  int x, y;
};

NOINLINE void stop(int where) { sink = where; }

static inline int scale(int value, int factor) {
  int scaled = value * factor;
  stop(1);
  return scaled + factor;
}

static inline int both(struct point p, int factor) {
  int x = scale(p.x, factor);
  int y = scale(p.y, factor + 1);
  return x + y;
}

NOINLINE int sum(const int *values, int count) {
  int total = 0;
  for (int i = 0; i < count; ++i) {
    total += values[i];
    stop(2);
  }
  return total;
}

NOINLINE int outer(struct point *p, int factor, double ratio) {
  int area = both(*p, factor);
  int values[3] = {area, factor, p->x};
  int total = sum(values, 3);
  stop(3);
  return total + (int)ratio;
}

int main(void) {
  struct point p = {3, 4};
  return outer(&p, 10, 2.5) == 110 ? 0 : 1;
}
