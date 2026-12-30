// The register of an undefined value that several operations read may be
// reloaded from a slot that nothing stores to. The check accepts that.
// RUN: lamvil -fno-clang -O2 -verify -c %s -o %t.o

int printf(const char *, ...);
extern int a[], b, c;
extern long g[][9];
char d;

int main() {
  int k, o;
  for (;;) {
    if (o)
      printf(&d);
    if (o)
      printf("%d");
    if (o)
      printf(&d);
    b = a[(char)g[c][k]];
    if (o)
      printf(&d);
  }
}
