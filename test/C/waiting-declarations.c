// Declarations in headers of the system are read when somebody uses one of their names.
// RUN: lamvil -std=gnu17 -w -fno-clang -isystem %S/Inputs %s -o %t && %t | FileCheck %s
// RUN: lamvil -std=gnu17 -w -fno-clang -I %S/Inputs %s -o %t && %t | FileCheck %s
// RUN: lamvil -std=gnu17 -w -fno-clang -isystem %S/Inputs -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=NM
#include <stdio.h>
#include <time.h>
#include <waiting.h>
// NM-DAG: t made
// NM-DAG: W later_weak{{$}}
// NM-DAG: T later_external
// NM-DAG: V later_weak_variable
struct Inner in = {4};
int kind = second;
Later l = {1, 2};
int typed = from_typedef;
struct Same same = {5};
union Union u = {6};
struct Only only = {8};
struct Later *later(struct Inner *i) { return l.a += i->i, &l; }
int Outer(void) { return 9; }
int other_name(int a) { return a * 11; }
int main() {
  time_t t = 0;
  struct tm *tm = gmtime(&t);
  // CHECK: 4 7 5 6 5 9 8 6 1 11 70
  printf("%d %d %d %d %d %d %d %d %d %d %d\n", kind, typed, same.x, u.i, later(&in)->a, Outer(), only.only,
         oldStyle(2, 3), ONE, renamed(1), tm->tm_year);
  fflush(stdout);
}
