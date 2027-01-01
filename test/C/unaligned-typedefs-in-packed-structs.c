// A struct with a member that is not at a multiple of the alignment of its type is passed in memory on x86-64. The
// alignment of a typedef does not count.
// RUN: lamvil -fno-clang %s -o %t && %t
// RUN: clang -w -DCALLER -c %s -o %t.caller.o && lamvil -fno-clang -O2 -DCALLEE -c %s -o %t.callee.o
// RUN: clang %t.caller.o %t.callee.o -o %t2 && %t2
// RUN: lamvil -fno-clang -O2 -DCALLER -c %s -o %t.caller.o && clang -w -DCALLEE -c %s -o %t.callee.o
// RUN: clang %t.caller.o %t.callee.o -o %t3 && %t3
#include <string.h>

#define STRUCT(Name, Type, Align, Offset)                                                                              \
  typedef Type Name##Member __attribute__((aligned(Align)));                                                           \
  typedef struct __attribute__((packed)) {                                                                             \
    char before[Offset];                                                                                               \
    Name##Member member;                                                                                               \
  } Name;
STRUCT(Long, long, 1, 2)
STRUCT(Int, int, 1, 6)
STRUCT(Double, double, 4, 4)
STRUCT(Complex, _Complex float, 2, 2)
STRUCT(Within, int, 1, 1)
#define ALL(X) X(Long) X(Int) X(Double) X(Complex) X(Within)

#define DECLARE(Name)                                                                                                  \
  int take##Name(Name s, int i);                                                                                       \
  Name make##Name(void);
ALL(DECLARE)

#ifndef CALLER
#define DEFINE(Name)                                                                                                   \
  int take##Name(Name s, int i) {                                                                                      \
    Name expected;                                                                                                     \
    memset(&expected, 5, sizeof expected);                                                                             \
    return i != 7 || memcmp(&s, &expected, sizeof s);                                                                  \
  }                                                                                                                    \
  Name make##Name(void) {                                                                                              \
    Name s;                                                                                                            \
    memset(&s, 6, sizeof s);                                                                                           \
    return s;                                                                                                          \
  }
ALL(DEFINE)
#endif

#ifndef CALLEE
int main(void) {
  int num_wrong = 0;
#define CALL(Name)                                                                                                     \
  {                                                                                                                    \
    Name s, expected;                                                                                                  \
    memset(&s, 5, sizeof s), num_wrong += take##Name(s, 7);                                                            \
    memset(&expected, 6, sizeof expected), s = make##Name();                                                           \
    num_wrong += memcmp(&s, &expected, sizeof s) != 0;                                                                 \
  }
  ALL(CALL)
  return num_wrong;
}
#endif
