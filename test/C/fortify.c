// glibc's functions with _FORTIFY_SOURCE: what fits, and which calls abort, against clang, in C and C++.
// RUN: clang -w -O2 -D_FORTIFY_SOURCE=2 %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify -O2 -D_FORTIFY_SOURCE=2 %s -o %t.c && %t.c | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 -D_FORTIFY_SOURCE=2 -x c++ %s -o %t.cxx && %t.cxx | diff %t.expected -
#include <stdarg.h>
#include <stdio.h>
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
  }
  printf("%s %d ", b.a, r);
}

int main() {
  struct rlimit no_core = {0, 0};
  setrlimit(RLIMIT_CORE, &no_core);
  for (int k = 0; k != 7; ++k)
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
