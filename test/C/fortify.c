// glibc's functions with _FORTIFY_SOURCE: what fits, and which calls abort, against clang, in C and C++.
// RUN: clang -w -O2 -D_FORTIFY_SOURCE=2 %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify -O2 -D_FORTIFY_SOURCE=2 %s -o %t.c && %t.c | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 -D_FORTIFY_SOURCE=2 -x c++ %s -o %t.cxx && %t.cxx | diff %t.expected -
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

// What is too long stays in the structure.
struct Buffer { char a[8]; char rest[56]; };
static volatile int five = 5;

static int viaVprintf(const char *f, ...) { va_list l; va_start(l, f); int r = vprintf(f, l); va_end(l); return r; }
static int viaVfprintf(const char *f, ...) { va_list l; va_start(l, f); int r = vfprintf(stdout, f, l); va_end(l); return r; }
static int viaVsprintf(struct Buffer *b, const char *f, ...) { va_list l; va_start(l, f); int r = vsprintf(b->a, f, l); va_end(l); return r; }

static void copy(char *to, const char *from, size_t n) { memcpy(to, from, n); }

static void run(int k, int n) {
  struct Buffer b = {{0}, {0}};
  const char *text = "0123456789" + 10 - n;
  int r = 0;
  switch (k) {
  case 0: strcpy(b.a, text); break;
  case 1: strcpy(b.a, "ab"); strcat(b.a, text + 2); break;
  case 2: r = sprintf(b.a, "%s", text); break;
  case 3: r = snprintf(b.a, n + 1, "%s", text); break;
  case 4: { struct Buffer c = {{0}, {0}}; r = viaVsprintf(&c, "%s", text); b = c; break; }
  case 5: { int p[2]; r = pipe(p) || write(p[1], text, n) != n || read(p[0], b.a, n) != n; break; }
  case 6: r = viaVprintf("%s %.1f ", text, 1.5) + viaVfprintf("%s ", text) + printf("%d ", n) + fprintf(stdout, "%d ", n); break;
  case 7: { char c[8]; copy(c, text, n), r = c[1]; break; }
  case 8: { char c[8]; memset(c, n, n), r = c[1]; break; }
  case 9: { char *c = (char *)malloc(8); memmove(c + 2, text, n - 2), r = c[3]; break; }
  case 10: { char *c = (char *)calloc(2, 4); memmove(c, text, n), r = c[1]; break; }
  }
  printf("%s %d ", b.a, r);
}

// Sizes that are known after inlining. Without a size in all cases there is none.
static inline __attribute__((always_inline)) void sizes(int line, const void *p) {
  printf("%d: %d %d %d %d\n", line, (int)__builtin_object_size(p, 0), (int)__builtin_object_size(p, 1), (int)__builtin_object_size(p, 2), (int)__builtin_object_size(p, 3));
}
#define SIZES(p) sizes(__LINE__, p)
char global[10];
static short internal[7];
__attribute__((weak)) char weak[10];
static __attribute__((noinline)) void unknown(char *p, int n) { SIZES(p + n); }
static void known(char *p, int n) { SIZES(p + n); }
static void objects() {
  char local[12], *p = local, *m = (char *)malloc(20), *v = (char *)malloc(five);
  SIZES(local + 5), SIZES(local + 12), SIZES(global + 3), SIZES(internal + 1), SIZES(weak);
  SIZES(five ? local : global), SIZES(five ? global + 4 : v), SIZES(m + 1), SIZES(v), SIZES(calloc(3, 5)), SIZES(realloc(m, 9));
  SIZES("text"), SIZES((char *)0), known(local, 4), known(global + 1, 2), unknown(local, 1), unknown(v, 2);
  for (int i = 0; i != five; ++i)
    ++p;
  SIZES(p);
  int n = 0;
  printf("%d %d\n", (int)__builtin_object_size(local + n++, 0), n);
}

int main() {
  objects();
  struct rlimit no_core = {0, 0};
  setrlimit(RLIMIT_CORE, &no_core);
  for (int k = 0; k != 11; ++k)
    for (int n = five; n <= 9; n += 4) {
      printf("%d %d: ", k, n), fflush(stdout);
      const pid_t p = fork();
      if (!p) {
        close(2);
        run(k, n), fflush(stdout), _exit(0);
      }
      int status;
      waitpid(p, &status, 0);
      puts(WIFSIGNALED(status) ? "aborts" : "ends"), fflush(stdout);
    }
}
