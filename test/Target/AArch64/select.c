// The generator for -O2: operations that become one instruction, frames, jump tables and unwinding.
// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang -verify -stats -O2 --target=arm64-apple-macosx15 -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS
// RUN: %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s
// RUN: %aarch64-objdump --macho --unwind-info %t.o | FileCheck %s --check-prefix=UNWIND

// Nothing is left to the generator for -O0.
// STATS-NOT: select:
// STATS-NOT: encode:
int printf(const char *, ...);
int leaf(int);

// CHECK-LABEL: _shifted:
// CHECK-NEXT:  sub w0, w0, w1, lsl #4
int shifted(int a, int b) { return a - (b << 4); }

// CHECK-LABEL: _nearer:
// CHECK-NEXT:  extr x0, x1, x0, #0x7
// CHECK-NEXT:  asr x1, x1, #7
// CHECK-NEXT:  ret
__int128 nearer(__int128 x) { return x >> 7; }

// CHECK-LABEL: _field:
// CHECK-NEXT:  ubfx w0, w0, #5, #8
unsigned field(unsigned a) { return a >> 5 & 255; }

// CHECK-LABEL: _masked:
// CHECK-NEXT:  ubfx x0, x0, #7, #25
unsigned long masked(unsigned long a) { return (a & 0xffffffff) >> 7; }

// CHECK-LABEL: _increment:
// CHECK-NEXT:  cmp w0, w1
// CHECK-NEXT:  cinc w0, w2, ge
int increment(int a, int b, int c) { return a < b ? c : c + 1; }

// CHECK-LABEL: _add_condition:
// CHECK-NEXT:  cmp w1, w2
// CHECK-NEXT:  cinc x0, x0, lt
long add_condition(long s, int a, int b) { return s + (a < b); }

// The low bits of a register are extended by the instruction that uses them.
// CHECK-LABEL: _compare_low:
// CHECK-NEXT:  cmp w1, w0, uxth
// CHECK-NEXT:  cset w0, hi
int compare_low(unsigned a, unsigned b) { return (a & 0xffff) < b; }
// CHECK-LABEL: _add_low:
// CHECK-NEXT:  add w0, w0, w1, uxtb #2
int add_low(int a, int b) { return a + ((b & 255) << 2); }
// CHECK-LABEL: _sub_low:
// CHECK-NEXT:  sub x0, x0, w1, sxth
long sub_low(long a, int b) { return a - (short)b; }
// CHECK-LABEL: _add_seven_bits:
// CHECK-NEXT:  and w1, w1, #0x7f
int add_seven_bits(int a, int b) { return a + (b & 127); }

// CHECK-LABEL: _or_zero:
// CHECK-NEXT:  cmp w0, #0x3
// CHECK-NEXT:  csel x0, x1, xzr, gt
long or_zero(int c, long a) { return c > 3 ? a : 0; }
// CHECK-LABEL: _zero_or:
// CHECK-NEXT:  cmp w0, #0x3
// CHECK-NEXT:  csel w0, w1, wzr, le
int zero_or(int c, int a) { return c > 3 ? 0 : a; }

// CHECK-LABEL: _bit:
// CHECK-NEXT:  tbnz w0, #0x6,
int bit(int a) { return a & 64 ? leaf(1) : 5; }

// Up to four numbers are returned in registers.
typedef struct { double x, y, z; } Vector;
// CHECK-LABEL: _scaled:
// CHECK-NEXT:  fmul d0, d0, d3
// CHECK-NEXT:  fmul d1, d1, d3
// CHECK-NEXT:  fmul d2, d2, d3
// CHECK-NEXT:  ret
Vector scaled(Vector a, double b) { return (Vector){a.x * b, a.y * b, a.z * b}; }

// Where a comparison is done again, all of its instructions are.
// CHECK-LABEL: _twice:
// CHECK:       cmp x20, x20
// CHECK-NEXT:  ccmp
// CHECK:       cmp x20, x20
// CHECK-NEXT:  ccmp
long twice(int a, int b, long c, long d) {
  unsigned long r;
  int overflows = __builtin_mul_overflow(a, b, &r);
  if (overflows)
    c = leaf(d);
  return leaf(c) + (overflows ? a : b);
}

// The store goes away last and leaves a test without a choice, which the next jump does not do.
static int position, count;
static short written[1];
int choose(int a) {
  int t[] = {8, 2, 8, 2, 8, 2, 8};
  if (t[position]) {
    if (!a)
      ++count;
  } else
    written[count] = 0;
  return 0;
}
// CHECK-LABEL: _afterChoice:
// CHECK-NOT:   cb{{n?}}z
// CHECK:       cmp w0, w1
// CHECK-NEXT:  b.ge
int afterChoice(int a, int b) {
  choose(1);
  if (a < b)
    leaf(1);
  return 5;
}

// A call needs the frame that the other path does without.
// CHECK-LABEL: _zero:
// CHECK-NEXT:  cbz w0,
// CHECK-NEXT:  stp x29, x30, [sp, #-0x10]!
// CHECK-NEXT:  mov x29, sp
// UNWIND:      _zero
// UNWIND:      compact encoding: 0x04000000
int zero(int a) { return a ? leaf(a) + 1 : 7; }

// CHECK-LABEL: _pair:
// CHECK-NEXT:  stp x1, x2, [x0, #0x18]
void pair(long *p, long a, long b) { p[3] = a; p[4] = b; }

// Products by 2^m +- 2^n, alone and in a sum, and others.
// CHECK-LABEL: _products:
// CHECK-NEXT:  lsl [[H:x[0-9]+]], x1, #6
// CHECK-NEXT:  sub {{x[0-9]+}}, [[H]], x1, lsl #3
// CHECK:       sub {{x[0-9]+}}, x1, x1, lsl #3
// CHECK:       mov [[C:x[0-9]+]], #0xb
// CHECK-NEXT:  mul {{x[0-9]+}}, x1, [[C]]
void products(long *p, long a) { p[0] = a * 56, p[1] = a * -7, p[2] = a * 11; }

// CHECK-LABEL: _sum24:
// CHECK-NEXT:  add w0, w0, w0, lsl #1
// CHECK-NEXT:  add w0, w1, w0, lsl #3
int sum24(int a, int b) { return b + a * 24; }

// CHECK-LABEL: _difference56:
// CHECK-NEXT:  add x1, x1, x0, lsl #3
// CHECK-NEXT:  sub x0, x1, x0, lsl #6
long difference56(long a, long b) { return b - a * 56; }

// CHECK-LABEL: _subscript:
// CHECK:       madd [[P:x[0-9]+]], x1, x2, x0
// CHECK-NEXT:  ldr w0, {{\[}}[[P]], #0x4]
int subscript(int (*p)[11], long i) { return p[i][1]; }

// CHECK-LABEL: _remainder1000:
// CHECK:       mov [[D:x[0-9]+]], #0x3e8
// CHECK-NEXT:  msub x0, {{x[0-9]+}}, [[D]], x0
long remainder1000(long a) { return a % 1000; }
// CHECK-LABEL: _remainder16:
// CHECK-NEXT:  and w[[#A:]], w0, #0xf
// CHECK-NEXT:  negs w[[#NEG:]], w0
// CHECK-NEXT:  and w[[#B:]], w[[#NEG]], #0xf
// CHECK-NEXT:  csneg w0, w[[#A]], w[[#B]], mi
int remainder16(int a) { return a % 16; }
// CHECK-LABEL: _remainder2:
// CHECK-NEXT:  cmp x0, #0x0
// CHECK-NEXT:  and x[[#BIT:]], x0, #0x1
// CHECK-NEXT:  cneg x0, x[[#BIT]], lt
long remainder2(long a) { return a % 2; }

// CHECK-LABEL: _tenth:
// CHECK:       smull [[P:x[0-9]+]], w0, {{w[0-9]+}}
// CHECK-NEXT:  asr [[P]], [[P]], #34
// CHECK-NEXT:  add w0, {{w[0-9]+}}, w0, lsr #31
int tenth(int a) { return a / 10; }

// A multiplier of 33 bits.
// CHECK-LABEL: _seventh:
// CHECK:       umulh x0, x0, {{x[0-9]+}}
// CHECK-NEXT:  ret
unsigned seventh(unsigned a) { return a / 7; }

// CHECK-LABEL: _eighth:
// CHECK-NEXT:  asr w1, w0, #31
// CHECK-NEXT:  add w0, w0, w1, lsr #29
// CHECK-NEXT:  asr w0, w0, #3
int eighth(int a) { return a / 8; }

// CHECK-LABEL: _repeated:
// CHECK-NEXT:  mov x0, #-0x5555555555555556
// CHECK-NEXT:  movk x0, #0xaaab
// CHECK-NEXT:  ret
unsigned long repeated(void) { return 0xaaaaaaaaaaaaaaab; }

// CHECK-LABEL: _pair_signed:
// CHECK-NEXT:  ldpsw x0, x1, [x0]
long pair_signed(int *p) { return (long)p[1] ^ (long)p[0] << 7; }

// The third store moves up, and the first of the others down.
// CHECK-LABEL: _pair_apart:
// CHECK-NEXT:  stp x1, x2, [x0]
// CHECK-NEXT:  str x3, [x0, #0x20]
// CHECK-NEXT:  add x4, x4, #0x1
// CHECK-NEXT:  stp x1, x4, [x0, #0x40]
void pair_apart(long *p, long a, long b, long c, long d) { p[0] = a, p[4] = c, p[1] = b, p[8] = a, p[9] = d + 1; }

// The store may change p[1].
// CHECK-LABEL: _no_pair:
// CHECK-NEXT:  ldr x3, [x0]
// CHECK-NEXT:  str x2, [x1]
// CHECK-NEXT:  ldr x0, [x0, #0x8]
long no_pair(long *p, long *q, long a) { long x = p[0]; q[0] = a; return x - p[1]; }

// CHECK-LABEL: _no_volatile_pair:
// CHECK-NEXT:  ldr w1, [x0]
// CHECK-NEXT:  ldr w0, [x0, #0x4]
int no_volatile_pair(volatile int *p) { int a = p[0]; return a - p[1]; }

// CHECK-LABEL: _large:
// CHECK-NEXT:  add x0, x0, #0x11, lsl #12
// CHECK-NEXT:  add x0, x0, #0x170
int large(char *p) { return p[70000]; }

// CHECK-LABEL: _tail:
// CHECK-NEXT:  add w0, w0, #0x1
// CHECK-NEXT:  b _leaf
int tail(int a) { return leaf(a + 1); }

// Below the stack pointer.
// CHECK-LABEL: _red_zone:
// CHECK-NOT:   sub sp
// CHECK:       ldur w0, [sp, #-0x1c]
// UNWIND:      _red_zone
// UNWIND:      compact encoding: 0x02000000
int red_zone(int i) { volatile int a[8]; a[i & 7] = i; return a[1]; }

// Registers are saved in the pairs that the unwinder knows. sp is not a number that other instructions can read.
// CHECK-LABEL: _dynamic:
// CHECK-NEXT:  stp x20, x19, [sp, #-0x20]!
// CHECK-NEXT:  stp x29, x30, [sp, #0x10]
// CHECK-NEXT:  add x29, sp, #0x10
// CHECK-NEXT:  mov x19, sp
// CHECK:       mov sp, x19
// CHECK-NEXT:  sub sp, x29, #0x10
// UNWIND:      _dynamic
// UNWIND:      compact encoding: 0x04000001
void dynamic(int n) { char a[n]; printf("%p%d", a, n); }

// CHECK-LABEL: _table:
// CHECK:       adrp [[T:x[0-9]+]], l_jump_table0@PAGE
// CHECK-NEXT:  add [[T]], [[T]], l_jump_table0@PAGEOFF
// CHECK:       ldrsw [[X:x[0-9]+]], {{\[}}[[T]], x{{[0-9]+}}, lsl #2]
// CHECK-NEXT:  add [[T]], [[T]], [[X]]
// CHECK-NEXT:  br [[T]]
int table(int x, int y) {
  switch (x) {
  case 0: return y * 3;
  case 1: return y + 7;
  case 2: return y ^ 5;
  case 3: return leaf(y);
  case 4: return y - 9;
  case 5: return y / 3;
  }
  return 100;
}

// CHECK-LABEL: _rotate_by:
// CHECK:       neg w1, w1
// CHECK-NEXT:  ror w0, w0, w1
// CHECK-NEXT:  ret
unsigned rotate_by(unsigned x, int n) { return x << n | x >> (32 - n); }
// Only logical instructions rotate an operand.
// CHECK-LABEL: _rotate:
// CHECK:       ror w{{[0-9]+}}, w0, #0xd
// CHECK-NEXT:  eor w{{[0-9]+}}, w{{[0-9]+}}, w0, ror #2
// CHECK-NEXT:  eor w{{[0-9]+}}, w{{[0-9]+}}, w0, ror #22
// CHECK-NEXT:  ror w{{[0-9]+}}, w1, #0x19
// CHECK-NEXT:  add
unsigned rotate(unsigned x, unsigned y) {
  return ((x >> 2 | x << 30) ^ (x >> 13 | x << 19) ^ (x >> 22 | x << 10)) + (y << 7 | y >> 25);
}
// CHECK-LABEL: _rotate_not:
// CHECK:       bic x0, x0, x1, ror #14
// CHECK-NEXT:  ret
unsigned long rotate_not(unsigned long x, unsigned long y) { return x & ~(y >> 14 | y << 50); }

// Vectors that are reloaded and then make room for others: not in v8 to v15, of which a call keeps only one half.
struct output { int n; float *q; };
void start(float (*)[24], float *);
static void product(const float *w, const float *a, float *q) {
  float re = 0, im = 0;
  for (int i = 0; i < 12; i++) {
    re += w[2 * i] * a[2 * i] - w[2 * i + 1] * a[2 * i + 1];
    im += w[2 * i] * a[2 * i + 1] + w[2 * i + 1] * a[2 * i];
  }
  q[0] = re, q[1] = im;
}
void moved_reload(struct output *b) {
  float w[4][24], a[24 * 512], q[2 * 512];
  start(w, a);
  for (int i = 0; i < 4; i++) {
    for (int j = 0; j < 512; j++) product(w[i], a + j * 24, q + j * 2);
    b->q[b->n + 1] = q[1023];
  }
}

// The flag is known where each path sets it, once GVN has the value of the load.
// CHECK-LABEL: _is_listed:
// CHECK-NOT:   uxth
// CHECK:       b _leaf
struct node { int key; struct node *next; } *list;
short is_missing;
int is_listed(int key) {
  is_missing = 1;
  for (struct node *n = list; n; n = n->next)
    if (n->key == key) {
      is_missing = 0;
      break;
    }
  return is_missing ? leaf(key) : leaf(key + 1);
}

// The callee may load both at once, which has to wait if they come from two stores.
// CHECK-LABEL: _widened:
// CHECK:       stp x{{[0-9]+}}, x{{[0-9]+}}, [sp]
void use_two(unsigned long *);
void widened(unsigned *p) {
  unsigned long two[2];
  two[0] = p[0];
  two[1] = p[1];
  use_two(two);
}

// A small structure needs no memory on its way through inlined calls.
// CHECK-LABEL: _thrice:
// CHECK-NEXT:  eor w0, w0, #0x1
// CHECK-NEXT:  uxtb w0, w0
// CHECK-NEXT:  ret
struct Byte { char value; };
static inline struct Byte invert(struct Byte b) { return (struct Byte){b.value ^ 1}; }
struct Byte thrice(struct Byte b) { return invert(invert(invert(b))); }

// A product and a sum of one expression are rounded once.
// CHECK-LABEL: _contracted:
// CHECK-NEXT:  fmsub d0, d0, d1, d2
double contracted(double a, double b, double c) { return c - a * b; }

// CHECK-LABEL: _two_statements:
// CHECK-NEXT:  fmul d0, d0, d1
// CHECK-NEXT:  fadd d0, d0, d2
double two_statements(double a, double b, double c) {
  double product = a * b;
  return product + c;
}

// The parts of a global have one address in a register.
static struct { int a, b; char c[90]; long far[600]; } parts;
extern int outer[9];
// CHECK-LABEL: _parts_of_symbols:
// CHECK:       adrp x[[#PARTS:]], {{.*}}
// CHECK-NEXT:  add x[[#PARTS]], x[[#PARTS]], _parts@PAGEOFF
// CHECK-NEXT:  stp w0, wzr, [x[[#PARTS]]]
// CHECK-NEXT:  strb w0, [x[[#PARTS]], #0x12]
// CHECK-NEXT:  adrp x16,
// CHECK-NEXT:  str x0, [x16
// CHECK-NEXT:  ret
void parts_of_symbols(long v) { parts.a = v, parts.b = 0, parts.c[10] = v, parts.far[590] = v; }
// CHECK-LABEL: _parts_of_external:
// CHECK-NEXT:  adrp x[[#OUTER:]],
// CHECK-NEXT:  ldr x[[#OUTER]], [x[[#OUTER]]
// CHECK-NEXT:  stp w0, w0, [x[[#OUTER]]]
// CHECK-NEXT:  ret
void parts_of_external(int v) { outer[0] = v, outer[1] = v; }
int use_parts(int i) { return parts.a + parts.b + parts.c[i] + parts.far[i]; }

// Extensions in other instructions.
// CHECK-LABEL: _less:
// CHECK-NEXT:  cmp x1, w0, sxtw
// CHECK-NEXT:  cset w0, gt
int less(int a, long b) { return a < b; }
// CHECK-LABEL: _equal_product:
// CHECK-NEXT:  cmp x0, w1, uxtw #2
int equal_product(unsigned long a, unsigned b) { return a == 4ul * b; }
// CHECK-LABEL: _equal_byte:
// CHECK:       cneg [[C:w[0-9]+]],
// CHECK-NEXT:  cmp w{{[0-9]+}}, [[C]], uxtb
int equal_byte(char *p, char c, int is_negative) { return (char)(is_negative ? -c : c) == *p; }
// Addresses extend an index of 32 bits, also one that several of them share.
// CHECK-LABEL: _signed_index:
// CHECK-NEXT:  ldr w0, [x0, w1, sxtw #2]
int signed_index(int *p, int i) { return p[i]; }
// CHECK-LABEL: _unsigned_index:
// CHECK-NEXT:  strb w2, [x0, w1, uxtw]
void unsigned_index(char *p, unsigned i, int v) { p[i] = v; }
// CHECK-LABEL: _shared_index:
// CHECK-NEXT:  ldr d0, [x0, w2, sxtw #3]
// CHECK-NEXT:  add x{{[0-9]+}}, x1, w2, sxtw #4
double shared_index(double *p, struct { double a, b; } *q, int i) { return p[i] + q[i].b; }
// Only the first can be extended on the way.
// CHECK-LABEL: _extended_once:
// CHECK-NEXT:  sxtw x[[#I:]], w1
// CHECK-NEXT:  ldr x{{[0-9]+}}, [x0, x[[#I]], lsl #3]
long extended_once(long *p, int i) { return p[i] ^ i; }
// CHECK-LABEL: _shifted_right:
// CHECK-NEXT:  sbfx x0, x0, #3, #29
long shifted_right(int i) { return i >> 3; }
// CHECK-LABEL: _negated_byte:
// CHECK:       cneg w{{[0-9]+}}, w{{[0-9]+}}, ne
// CHECK-NEXT:  strb
void negated_byte(char *p, int v, int is_negative) { char c = v * 3; *p = is_negative ? -c : c; }

// The instruction that saves x19 also saves x20.
// CHECK-LABEL: _saved_in_pairs:
// CHECK:       mov w19, w0
// CHECK-NEXT:  mov w20, w1
int saved_in_pairs(int a, int b) {
  leaf(a), leaf(a);
  return leaf(a) ? leaf(a + b) + a : a;
}

// Fields that are loaded and stored make no pairs.
struct fields { long a, b, c, d; };
// CHECK-LABEL: _updated_fields:
// CHECK-NOT:   {{ldp|stp}}
// CHECK:       ret
void updated_fields(struct fields *p) { p->a += p->c, p->b += p->d; }
// Each iteration has others.
// CHECK-LABEL: _updated_elements:
// CHECK:       ldp x[[#A:]], x[[#B:]], [x0]
// CHECK:       stp x{{[0-9]+}}, x{{[0-9]+}}, [x0]
void updated_elements(struct fields *p, long n) {
  for (; p->c != n; ++p)
    p->a ^= n, p->b ^= p->d;
}
// CHECK-LABEL: _copied_fields:
// CHECK-NEXT:  ldp x[[#A:]], x[[#B:]], [x1]
// CHECK-NEXT:  stp x[[#A]], x[[#B]], [x0]
void copied_fields(struct fields *p, struct fields *q) { p->a = q->a, p->b = q->b; }

// The second compare only counts if the first does not decide.
// CHECK-LABEL: _both:
// CHECK-NEXT:  cmp w0, #0x3
// CHECK-NEXT:  ccmp w1, #0x9, #0x0, gt
// CHECK-NEXT:  cset w0, lt
int both(int a, int b) { return a > 3 && b < 9; }
// CHECK-LABEL: _any:
// CHECK-NEXT:  cmp w0, #0x3
// CHECK-NEXT:  ccmn w1, #0x1, #0x4, le
// CHECK-NEXT:  ccmp x2, x3, #0x2, ne
// CHECK-NEXT:  cset w0, hs
int any(int a, int b, unsigned long c, unsigned long d) { return a > 3 || b == -1 || c >= d; }
// CHECK-LABEL: _both_floats:
// CHECK-NEXT:  fcmp d0, d1
// CHECK-NEXT:  fccmp s2, s3, #0x0, mi
// CHECK-NEXT:  cset w0, eq
int both_floats(double a, double b, float c, float d) { return a < b && c == d; }
// cmp has more immediates.
// CHECK-LABEL: _large_second:
// CHECK-NEXT:  cmp w1, #0x64
// CHECK-NEXT:  ccmp w0, #0x3, #0x4, eq
// CHECK-NEXT:  cset w0, gt
int large_second(int a, int b) { return a > 3 & b == 100; }
// Two conditions become one first.
// CHECK-LABEL: _less_or_greater:
// CHECK:       orr w[[#A:]],
// CHECK-NEXT:  cmp w[[#A]], #0x0
// CHECK-NEXT:  ccmp w0, #0x3, #0x4, ne
// CHECK-NEXT:  cset w0, gt
int less_or_greater(double a, double b, int c) { return __builtin_islessgreater(a, b) && c > 3; }

// A test of the sign needs no extension and no constant.
// CHECK-LABEL: _high_short:
// CHECK-NEXT:  add w[[#A:]], w0, w1
// CHECK-NEXT:  tbnz w[[#A]], #0xf,
int high_short(unsigned short a, unsigned short b) {
  unsigned short sum = a + b;
  return sum >= 0x8000 ? leaf(a) : 1;
}
// CHECK-LABEL: _positive_char:
// CHECK-NEXT:  add w[[#A:]], w0, w1
// CHECK-NEXT:  tb{{n?}}z w[[#A]], #0x7,
int positive_char(int a, int b) { return (signed char)(a + b) > -1 ? leaf(a) : 1; }
// CHECK-LABEL: _low_word:
// CHECK-NEXT:  tb{{n?}}z x0, #0x3f,
int low_word(unsigned long a) { return a <= ~0ul >> 1 ? leaf(a) : 1; }
// The next bounds are none.
// CHECK-LABEL: _not_only_sign:
// CHECK:       cmp w0, #0x8, lsl #12
// CHECK:       cmn w{{[0-9]+}}, #0x2
int not_only_sign(unsigned short a, signed char b) { return (a > 0x8000) + (b >= -1); }

// The upper bits of a narrow select stay 0, as the difference reads them.
// CHECK-LABEL: _narrow_mask:
// CHECK-NOT:   csetm
// CHECK:       mov x{{[0-9]+}}, #0xffff
// CHECK-NOT:   cinc
// CHECK:       sub w0,
// CHECK-NEXT:  ret
int narrow_mask(int a, int b, unsigned short *p, int d) {
  unsigned short v = (a < b ? 0 : 65535) ^ *p;
  return v - d;
}
// CHECK-LABEL: _narrow_not:
// CHECK-NOT:   cinv
// CHECK:       eor w[[#NOT:]], w[[#PLAIN:]], #0xff
// CHECK-NEXT:  csel w{{[0-9]+}}, w[[#PLAIN]], w[[#NOT]]
int narrow_not(const unsigned char *a, int n, int k) {
  unsigned char v = n;
  int s = 0;
  for (int i = 0; i < n; i++) {
    unsigned char x = a[i];
    if (a[i + 1] < k)
      v = x;
    else
      v = ~x;
    if (i >= v - i)
      v ^= a[i + 2];
    s += v;
  }
  return s;
}
// A branch that depends on data becomes selects, and two stores become one.
// CHECK-LABEL: _decode_bit:
// CHECK-NOT:   b.
// CHECK:       cmp w2, w[[#BOUND:]]
// CHECK-NEXT:  csel w[[#BIT:]],
// CHECK-NEXT:  strh w[[#BIT]], [x0]
// CHECK:       csel w[[#]], w[[#BOUND]],
// CHECK:       csel w0, w2,
// CHECK-NEXT:  ret
unsigned decode_bit(unsigned short *p, unsigned range, unsigned code, unsigned *result) {
  unsigned bit = *p, bound = (range >> 11) * bit;
  if (code < bound)
    range = bound, *p = bit + ((2048 - bit) >> 5);
  else
    range -= bound, code -= bound, *p = bit - (bit >> 5);
  *result = range;
  return code;
}
// The selects for one compare are next to each other.
// CHECK-LABEL: _maximum:
// CHECK:       ldp x[[#A:]], x[[#B:]], [x
// CHECK-NOT:   b.
// CHECK:       cmp x[[#]], x[[#B]]
// CHECK-NEXT:  csel
// CHECK-NEXT:  cmp x[[#]], x[[#A]]
// CHECK-NEXT:  csel
// CHECK-NEXT:  csel
// CHECK-NEXT:  csel
// CHECK-NOT:   csel
// CHECK:       b.
long maximum(long *p, long n) {
  long a = 0, b = 0;
  for (long i = 0; i < n; ++i) {
    long c = p[2 * i], d = p[2 * i + 1];
    if (a < c)
      a = c, b = d;
    else if (a == c && b < d)
      b = d;
  }
  return a ^ b;
}
// Several selects test the same bit.
// CHECK-LABEL: _tested_bit:
// CHECK-NEXT:  ldp
// CHECK-NEXT:  tst w0, #0x10000
// CHECK-NOT:   {{tst|cmp}}
// CHECK-COUNT-2: csel
// CHECK:       ret
void tested_bit(int flags, long *restrict p, long *restrict q) {
  long a = p[0], b = p[1];
  if (flags & 0x10000)
    a = a * 3 + 1, b = b * 5 + a;
  q[0] = a, q[1] = b;
}
// These stay: an access that may fault, one that the program must not see, one that takes long, and a rare case.
// CHECK-LABEL: _guarded:
// CHECK:       cb{{n?}}z x0,
// CHECK-LABEL: _one_store:
// CHECK:       b.
// CHECK-LABEL: _slow:
// CHECK:       b.
// CHECK-LABEL: _rare:
// CHECK:       b.
int guarded(int *p) { return p ? *p : 0; }
void one_store(int a, int b, int *p, int *q) {
  if (a < b)
    *p = a;
  else
    *q = b;
}
double slow(double a, double b) { return a < b ? a * b * b * b * b * b : b; }
long rare(long a, long b) {
  if (__builtin_expect(a < b, 0))
    a = a * 7 + b;
  return a;
}

// A probability below 99% leaves the select.
// CHECK-LABEL: _uncertain:
// CHECK:       csel
long uncertain(long a, long b) {
  if (__builtin_expect_with_probability(a < b, 0, 0.9))
    a = a * 7 + b;
  return a;
}

// Blocks that are the same are there once, and one that only jumps to the epilogue is not there.
// CHECK-LABEL: _same_blocks:
// CHECK:       b.eq 0x[[#%x,HUNDRED:]]
// CHECK:       b.eq 0x[[#HUNDRED]]
// CHECK:       cbnz w1, 0x[[#%x,EPILOGUE:]]
// CHECK:       [[#HUNDRED]]: mov x0, #0x64
// CHECK-NEXT:  b
// CHECK-NEXT:  mov x0, #0x0
// CHECK-NEXT:  [[#EPILOGUE]]: ldp x29, x30,
// CHECK-NOT:   b
// CHECK:       ret
int same_blocks(int *p, int a, int b) {
  int v;
  leaf(0);
  do {
    v = 100;
    if (a == p[0])
      continue;
    if (b == p[1])
      continue;
    v = leaf(a);
    if (p[2])
      return v;
  } while (leaf(v));
  return 0;
}

// The same behind a return, where the state of the frame is set again.
// CHECK-LABEL: _behind_return:
// CHECK:       cbnz w0, 0x[[#%x,THREE:]]
// CHECK:       cbnz w19, 0x[[#THREE]]
// CHECK:       ret
// CHECK-NEXT:  [[#THREE]]: mov x1, #0x3
// CHECK-NEXT:  b
// CHECK-NOT:   mov
// CHECK-LABEL: _not_contracted:
int behind_return(int *p) {
  int v = 3;
  if (p[0])
    goto end;
  leaf(1);
  if (p[1])
    goto end;
  leaf(2);
  if (p[2])
    goto end;
  v = leaf(3);
end:
  leaf(v);
  return v;
}

#pragma STDC FP_CONTRACT OFF
// CHECK-NEXT:  fmul d0, d0, d1
// CHECK-NEXT:  fadd d0, d0, d2
double not_contracted(double a, double b, double c) { return a * b + c; }

// A call keeps only the lower halves of v8 to v15, so an argument of 128 bits goes to memory.
// CHECK-LABEL: _vector_across_calls:
// CHECK-NOT:     v8
// CHECK:         str q0, [sp
// CHECK:         bl _leaf
// CHECK:         ldr q0, [sp
// CHECK:         str q0, [x
// CHECK:         ret
typedef float V4f __attribute__((vector_size(16)));
void vector_across_calls(V4f v, int n, V4f *p) {
  for (int i = 0; i < n; ++i) {
    leaf(i);
    p[i] = v;
  }
}
