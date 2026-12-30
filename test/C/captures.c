// Variables whose address goes nowhere: only hidden can be in a register in the
// loop, and nobody reads unread.
// RUN: lamvil -fno-clang -O2 -verify -emit-llvm %s -o - | FileCheck %s --implicit-check-not='store i32'

static int kept, hidden, unread, compared, listed;
static int *list[] = {&listed};
__attribute__((used)) static int used;

// CHECK:      phi i32
// CHECK:      store i32 {{.*}} @kept
// CHECK:      store i32 {{.*}} @compared
// CHECK:      store i32 {{.*}} @listed
// CHECK:      store i32 {{.*}} @used
// CHECK:      br i1
// CHECK:      store i32 {{.*}} @hidden
void sum(const int *p, int n) {
  for (int i = 0; i < n; ++i)
    hidden += p[i], kept += p[i], compared += p[i], listed += p[i], used += p[i];
  unread = n;
}
int get(void) { return hidden; }
int *give(int *p) { return p == &compared ? &kept : list[*p]; }

// strcmp does not keep the addresses, so nothing changes the copies and the result is known.
// CHECK-LABEL: @compare(
// CHECK-NOT:     call
// CHECK:         ret i32 0
char *strcpy(char *, const char *);
int strcmp(const char *, const char *);
void unknown(void);
int compare(void) {
  char a[] = "one", b[4];
  strcpy(b, "two");
  return strcmp(a, b) > 0;
}
// CHECK-LABEL: @length(
// CHECK:         call void @unknown()
// CHECK-NOT:     load
// CHECK:         ret i32
unsigned long strlen(const char *);
int length(char c) {
  char a[8] = {c, 0};
  int n = strlen(a);
  a[0] = c;
  unknown();
  return n + a[0];
}
