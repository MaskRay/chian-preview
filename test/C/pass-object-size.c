// overloadable and pass_object_size as glibc's headers use them for _FORTIFY_SOURCE, against clang.
// RUN: clang -w %s -o %t.ref && lamvil -w -fno-clang -verify %s -o %t.O0 && lamvil -w -fno-clang -verify -O2 %s -o %t.O2
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
// RUN: not lamvil -fno-clang -ferror-limit=0 -DERRORS -fsyntax-only %s 2>&1 | FileCheck %s
int printf(const char *, ...);
// Linux leaves the attributes away without this.
#if !__has_attribute(pass_object_size) || !__has_attribute(__pass_dynamic_object_size__)
#error no pass_object_size
#endif
#define SIZE(mode) __attribute__((pass_object_size(mode)))
#define OVERLOADABLE __attribute__((overloadable))
#define SIZE_OF(p, mode) ((int)__builtin_object_size(p, mode))

// The one that is not overloadable has the plain name. A call prefers the one with the size, an address the other.
int copy(char *to, const char *from) { return -7; }
extern inline __attribute__((always_inline, gnu_inline)) OVERLOADABLE int copy(char *const SIZE(1) to, const char *from) {
  return SIZE_OF(to, 1);
}
int copy(char *to, const char *from);
int (*address)(char *, const char *) = copy;

// By the number of arguments, as open().
int with_mode(const char *path, int flags, ...) { return flags; }
static OVERLOADABLE int with_mode(const char *const SIZE(0) path, int flags) { return SIZE_OF(path, 0) + flags; }
static OVERLOADABLE int with_mode(const char *const SIZE(0) path, int flags, int mode) { return SIZE_OF(path, 0) + mode; }

// The size does not make it the same as one with a parameter for it.
static OVERLOADABLE int same(void *const SIZE(0) p);
static OVERLOADABLE int same(void *const SIZE(0) q) { return SIZE_OF(q, 0); }
static OVERLOADABLE int same(void *p, unsigned long size) { return 100 + size; }

static int dynamic(void *const __attribute__((pass_dynamic_object_size(0))) p) { return __builtin_dynamic_object_size(p, 0); }
static int handOn(void *const SIZE(0) p) { return dynamic(p); }
static int variadic(void *const SIZE(0) a, char *const SIZE(1) b, ...) {
  __builtin_va_list list;
  __builtin_va_start(list, b);
  int sum = __builtin_va_arg(list, int);
  sum += __builtin_va_arg(list, double);
  __builtin_va_end(list);
  return SIZE_OF(a, 0) * 1000 + SIZE_OF(b, 1) * 10 + sum;
}

// The mangled name of a type without a prototype has no parameters, not even "v".
#define STRING(x) #x
#define NAME(prefix, name) __asm__(STRING(prefix) name)
OVERLOADABLE int call(int (*f)()) { return f(3); }
int call_by_name(int (*f)()) NAME(__USER_LABEL_PREFIX__, "_Z4callPFiE");
static int twice(int n) { return 2 * n; }

int main(void) {
  printf("%d\n", call_by_name(twice));
  char b[8];
  struct { char c[4]; int i; } s;
  printf("%d %d %d\n", copy(s.c, ""), copy(b + 3, ""), address(b, ""));
  printf("%d %d %d\n", with_mode(b, 1), with_mode(b, 1, 20), with_mode(b, 1, 2, 3));
  printf("%d %d\n", same(b), same(b, 3));
  printf("%d %d %d\n", dynamic(b), handOn(&s), variadic(&s, s.c, 1, 2.0));
}

#ifdef ERRORS
static int one(void *const SIZE(0) p) { return 0; }
// CHECK: [[#@LINE+1]]:{{.*}}error: cannot take address of function 'one'
int (*address_of_one)(void *) = one;
// CHECK: [[#@LINE+1]]:{{.*}}error: pass_object_size attribute only applies to constant pointer arguments
static int not_const(void *SIZE(0) p) { return 0; }
#endif
