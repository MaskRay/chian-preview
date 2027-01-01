// gdb shows inlined calls, arguments and variables as with clang. At -O2 a value may be lost, but not wrong.
// REQUIRES: gdb
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: lamvil -fno-clang -g -O0 a.c -o O0 && %gdb -x commands O0 | FileCheck %s --check-prefixes=CHECK,O0
// RUN: lamvil -fno-clang -g -O2 a.c -o O2 && %gdb -x commands O2 | FileCheck %s --check-prefixes=CHECK,O2

// CHECK:      #0 stop (where=1) at a.c:8
// CHECK-NEXT: #1 scale (value=3, factor=10) at a.c:12
// CHECK-NEXT: #2 both (p={x = 3, y = 4}, factor=10) at a.c:17
// CHECK-NEXT: #3 outer (p={{.*}}, factor=10, ratio=2.5) at a.c:32
// CHECK-NEXT: #4 main () at a.c:114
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

// CHECK:      #0 stop (where=4)
// O0-NEXT:    #1 helperA
// O2-NEXT:    #1 {{helperA|two}} (
// CHECK:      #0 stop (where=5)
// CHECK-NEXT: #1 calc (n={{4|<optimized out>}})
// O0-NEXT:    #2 helperA (v=3)
// CHECK-NEXT: two (
// CHECK:      #0 stop (where=6)
// O0-NEXT:    #1 helperB
// O2-NEXT:    #1 {{helperB|two}} (
// CHECK:      #0 stop (where=5)
// CHECK-NEXT: #1 calc
// O0-NEXT:    #2 helperB (w=4)
// CHECK-NEXT: two (

// The function does not keep its parameters: gdb asks the callers.
// CHECK:      #0 stop (where=7)
// CHECK-NEXT: #1 lost (constant=7, kept=1, address={{.*}}, text="text", ratio=0.5) at
// CHECK-NEXT: #2 pass (kept=1, text="text") at
// CHECK:      #0 stop (where=7)
// CHECK-NEXT: #1 lost (constant=8, kept=2, address={{.*}}, text="other", ratio=1.5) at
// CHECK-NEXT: #2 main () at
// gdb evaluates entry values of inlined calls in the wrong frame.
// CHECK:      #0 stop (where=9)
// CHECK-NEXT: #1 inner (n={{12|<optimized out>}}) at
// CHECK-NEXT: #2 around (n={{12|<optimized out>}}) at
// CHECK-NEXT: #3 keep (n=12) at
// CHECK:      #0 stop (where=8)
// CHECK-NEXT: #1 leaf (n={{12|<optimized out>}}) at
// CHECK-NEXT: #2 inlined (n={{12|<optimized out>}}) at
// CHECK-NEXT: #3 middle (n={{12|<optimized out>}}) at
// CHECK-NEXT: #4 keep (n=12) at
// The caller has only what it adds the constants to.
// CHECK:      #0 stop (where=10)
// CHECK-NEXT: #1 sums (a=-4, b=-4, text="def", c=-1) at
// CHECK-NEXT: #2 add (n=-5, m=3, text="abcdef", k={{0|<optimized out>}}) at
// The breakpoint stops in each call.
// CHECK:      #0 length (type={{20|<optimized out>}}) at
// CHECK-NEXT: #0 length (type={{3|<optimized out>}}) at
// CHECK-NEXT: #0 length (type={{30|<optimized out>}}) at
// CHECK-NEXT: #0 length (type={{5|<optimized out>}}) at
// CHECK-NOT:  #0 length
// CHECK:      exited normally

//--- commands
set print frame-arguments all
set print address off
set print entry-values no
break stop
commands
silent
backtrace
up
info locals
continue
end
break length
commands
silent
backtrace 1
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

NOINLINE int calc(int n) {
  stop(5);
  return n * 5;
}

static inline int helperA(int v) { stop(4); return calc(v + 1); }
static inline int helperB(int w) { stop(6); return calc(w + 1); }

// At -O2, both helpers share the code of their calls, which then belongs to two().
NOINLINE int two(int k, int n) {
  int r = n;
  if (__builtin_expect(k == 1, 0))
    r = helperA(n);
  else if (__builtin_expect(k == 2, 0))
    r = helperB(n);
  sink = r;
  return r;
}

// The caller's registers are needed for other values.
NOINLINE void lost(int constant, long kept, struct point *address, const char *text, double ratio) {
  __asm__ volatile("" ::: "rbx", "r12", "r13", "r14", "r15");
  stop(7), ({ __asm__ volatile(""); }); // No tail call.
}

NOINLINE void pass(long kept, const char *text) {
  struct point here = {1, 2};
  lost(7, kept, &here, text, 0.5);
  sink = here.x;
}

// The caller has the argument in a register, which has another value in the frame of an inlined call.
NOINLINE int leaf(int n) {
  __asm__ volatile("" ::: "rdi");
  stop(8);
  return sink;
}

static inline int inner(int n) {
  __asm__ volatile("" ::: "rdi", "rbx");
  stop(9);
  return sink;
}

static inline int inlined(int n) { return leaf(n) + 1; }

NOINLINE int around(int n) { return inner(n) + 1; }

NOINLINE int middle(int n) { return inlined(n) + 1; }

NOINLINE int keep(int n) { return around(n) + middle(n) + n; }

NOINLINE int sums(int a, long b, const char *text, int c) {
  stop(10);
  return 1;
}
NOINLINE int add(int n, long m, const char *text, int k) { return sums(n + 1, m - 7, text + 3, k - 1) + n + m + text[0]; }

// The code of the call that runs first is laid out behind the other one.
static const unsigned char sizes[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
static inline unsigned length(unsigned type) {
  if (type >= 12)
    return (type - 12) / 2;
  return sizes[type];
}

NOINLINE unsigned total(const unsigned *types, int count) {
  unsigned sum = 0;
  for (int i = 0; i < count; ++i)
    sum += length(types[i]);
  return sum;
}

int main(void) {
  struct point p = {3, 4};
  if (outer(&p, 10, 2.5) != 110 || two(1, 3) != 20 || two(2, 4) != 25)
    return 1;
  pass(1, "text");
  void (*volatile pointer)(int, long, struct point *, const char *, double) = lost;
  void (*function)(int, long, struct point *, const char *, double) = pointer;
  function(8, 2, &p, "other", 1.5);
  if (sink != 7 || function != lost)
    return 2;
  if (keep(sink + 5) != 32)
    return 3;
  if (add(-5, 3, "abcdef", 0) != 96)
    return 4;
  const unsigned types[] = {20, 3, 30, 5};
  return total(types, 4) != 23;
}
