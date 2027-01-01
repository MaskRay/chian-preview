// The output of a preprocessor as the source: .i, .ii and -x [c++-]cpp-output. Nothing is a macro, and line markers say
// where the text comes from.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: lamvil -fno-clang -DVALUE=1 -g -c a.i -o a.o && llvm-dwarfdump --debug-info a.o | FileCheck a.i
// RUN: lamvil++ -fno-clang -c class.ii -o class.o && lamvil -fno-clang -x c++-cpp-output -c class.txt -o class2.o
// RUN: lamvil -fno-clang -x cpp-output -c - -o stdin.o < a.i
// RUN: not lamvil -fno-clang -DVALUE=1 -fsyntax-only -ferror-limit=0 names.i 2>&1 | FileCheck names.i
// The same object as from the source, also where the optimizer asks what is in a header.
// RUN: lamvil++ -fno-clang -O2 -c main.cpp -o main.o && lamvil++ -fno-clang -E main.cpp -o main.ii && \
// RUN:   lamvil++ -fno-clang -O2 -c main.ii -o preprocessed.o && cmp main.o preprocessed.o

//--- a.i
# 1 "dir/original.c"
# 1 "<built-in>"
# 1 "dir/original.c"
# 1 "dir/header.h" 1 3
static inline int one(void) { return 1; }
# 2 "dir/original.c" 2
#pragma pack(1)
struct Packed { char c; int i; };
_Static_assert(sizeof(struct Packed) == 5, "");
#ident "text"
int f(void) { return one(); }
// CHECK:     DW_AT_name ("dir/original.c")
// CHECK:     DW_AT_name ("f")
// CHECK:     DW_AT_decl_line (6)

//--- names.i
#define DEFINED 1
// CHECK: names.i:3:9: error: use of undeclared identifier 'DEFINED'
int a = DEFINED;
// CHECK: names.i:5:9: error: use of undeclared identifier 'VALUE'
int b = VALUE;
// CHECK: names.i:7:9: error: use of undeclared identifier '__LINE__'
int c = __LINE__;
// CHECK: names.i:9:9: error: use of undeclared identifier '__GNUC__'
int d = __GNUC__;

//--- class.ii
class C { int i; } c;
//--- class.txt
class C { int i; } c;

//--- header.h
struct Text {
  const char *p;
  Text(const char *s) : p(s) { while (*s) ++s, ++size; for (int i = 0; i != 9; ++i) size += sum(i) * sum(size); }
  static int sum(int n) { int s = 0; for (int i = 0; i < n; ++i) s += i * n ^ s; return s; }
  int size = 0;
};
//--- main.cpp
#include "header.h"
int f(const char *s) { return Text(s).size + Text(s + 1).size; }
