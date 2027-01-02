// The convention of arm64 macOS: what clang does, on a Mac both can call each other.
// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -c %s -o %t.o && %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s
struct Floats { float a, b, c; };
struct Mixed { double d[3]; long double e; };
struct Big { long v[3]; };
struct Two { long a; int b; };
struct Wide { __int128 v; };
void takes(int, ...);

// Up to four numbers of one size have registers, or are all on the stack without padding.
// CHECK-LABEL: _floats:
// CHECK:       ldr s{{[0-9]+}}, [x29, #0x10]
// CHECK:       ldr s{{[0-9]+}}, [x29, #0x14]
// CHECK:       ldr s{{[0-9]+}}, [x29, #0x18]
// CHECK:       ldr s{{[0-9]+}}, [x29, #0x1c]
// CHECK:       stur d3, [x29
// CHECK:       stur s6, [x29
float floats(struct Mixed m, struct Floats f, struct Floats on_stack, float after) { return on_stack.c + after; }

// CHECK-LABEL: _mixed:
// CHECK:       ldur d0, [x29
// CHECK:       ldur d1, [x29
// CHECK:       ldur d2, [x29
// CHECK:       ldur d3, [x29
struct Mixed mixed(void) { struct Mixed m = {{1, 2, 3}, 4}; return m; }

// Small arguments are packed on the stack. An i128 needs no even register, and one that does not fit into the
// registers leaves none for the next argument.
// CHECK-LABEL: _packed:
// CHECK-DAG:   ldr{{.*}}, [x29, #0x10]
// CHECK-DAG:   ldr{{.*}}, [x29, #0x18]
// CHECK-DAG:   ldrb{{.*}}, [x29, #0x20]
// CHECK-DAG:   ldrh{{.*}}, [x29, #0x22]
// CHECK:       ret
int packed(int a, __int128 b, struct Two c, long d, long e, struct Wide f, char g, short h) { return g + h + (int)f.v + d + (int)b; }

// A struct of more than 16 bytes is a pointer to a copy, and x8 is the address of such a result.
// CHECK-LABEL: _big:
// CHECK:       stur x0, [x29
// CHECK:       str q16, [x8]
struct Big big(struct Big b) { b.v[1] = 2; return b; }

// Unnamed arguments are on the stack, in 8 bytes at least.
// CHECK-LABEL: _variadic:
// CHECK-DAG:   str {{x[0-9]+}}, [sp]
// CHECK-DAG:   str {{d[0-9]+}}, [sp, #0x8]
// CHECK-DAG:   str {{d[0-9]+}}, [sp, #0x10]
// CHECK-DAG:   mov x0, #0x1
// CHECK:       bl _takes
void variadic(void) { takes(1, 2, 3.0, 4.0L); }

// The caller aligns doubles to 8 bytes also in a struct with more, but numbers to 16.
// CHECK-LABEL: _next_doubles:
// CHECK-NOT:   #0xfffffffffffffff0
// CHECK-LABEL: _next_longs:
// CHECK:       and x{{[0-9]+}}, x{{[0-9]+}}, #0xfffffffffffffff0
struct Doubles { double a, b; } __attribute__((aligned(16)));
struct Longs { long a, b; } __attribute__((aligned(16)));
double next_doubles(__builtin_va_list l) { return __builtin_va_arg(l, struct Doubles).b; }
long next_longs(__builtin_va_list l) { return __builtin_va_arg(l, struct Longs).b; }

// The caller aligns a packed struct of vectors to 8 bytes, as va_arg does.
// CHECK-LABEL: _next_packed:
// CHECK-NOT:   #0xfffffffffffffff0
// CHECK-LABEL: _pass_packed:
// CHECK-DAG:   stur q{{[0-9]+}}, [sp, #0x8]
// CHECK-DAG:   stur q{{[0-9]+}}, [sp, #0x18]
// CHECK-DAG:   str x{{[0-9]+}}, [sp, #0x28]
// CHECK:       bl _takes
typedef int Ints __attribute__((vector_size(16)));
struct __attribute__((packed)) Packed { Ints v[2]; };
int next_packed(__builtin_va_list l) { return __builtin_va_arg(l, struct Packed).v[1][0]; }
void pass_packed(struct Packed *p) { takes(1, 7l, *p, 8l); }
// Vectors of 8 bytes are aligned like doubles, not like their struct.
// CHECK-LABEL: _next_halves:
// CHECK-NOT:   #0xfffffffffffffff0
// CHECK-LABEL: _pass_halves:
// CHECK-DAG:   str d{{[0-9]+}}, [sp, #0x8]
// CHECK-DAG:   str d{{[0-9]+}}, [sp, #0x10]
// CHECK:       bl _takes
typedef int HalfInts __attribute__((vector_size(8)));
struct __attribute__((aligned(16))) Halves { HalfInts v[2]; };
int next_halves(__builtin_va_list l) { return __builtin_va_arg(l, struct Halves).v[1][0]; }
void pass_halves(struct Halves *p) { takes(1, 7l, *p); }
// The alignment of the typedef has no effect.
// CHECK-LABEL: _next_low:
// CHECK:       and x{{[0-9]+}}, x{{[0-9]+}}, #0xfffffffffffffff0
typedef Ints LowInts __attribute__((aligned(4)));
int next_low(__builtin_va_list l) { return __builtin_va_arg(l, LowInts)[0]; }

// The caller extends small arguments, the callee the result.
// CHECK-LABEL: _extended:
// CHECK:       sxtb x0,
// CHECK:       bl _extended
// CHECK:       sxtb x0,
signed char extended(signed char c) { return extended(c * 3) * 5; }

// Vectors have at most the alignment of a register, and structs of up to four have registers.
typedef float Vector __attribute__((vector_size(16)));
struct Vectors { Vector a, b; };
struct Long { int a; int b __attribute__((vector_size(32))); };
_Static_assert(sizeof(struct Long) == 48, "");
// CHECK-LABEL: _vectors:
// CHECK:       stur q1, [x29
// CHECK:       ldur q0, [x29
// CHECK-NEXT:  ldur q1, [x29
struct Vectors vectors(struct Vectors v) { return v; }

// The library returns the parts of complex numbers in two registers, and has no functions for long double.
// CHECK-LABEL: _quotient:
// CHECK:       bl ___divsc3
// CHECK-NEXT:  fmov d0, d1
float quotient(float _Complex a, float _Complex b) { return __imag__(a / b); }
// CHECK-LABEL: _library:
// CHECK:       bl ___muldc3
// CHECK:       bl ___divdc3
// CHECK:       bl ___powidf2
long double library(long double _Complex a, int n) { return __builtin_powil(__real__(a * a / a), n); }

// The least normal number is that of double.
// CHECK-LABEL: _is_normal:
// CHECK:       mov x17, #0x10000000000000{{$}}
int is_normal(long double x) { return __builtin_isnormal(x); }
