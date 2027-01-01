// C++11 has no conversion of a string literal to "char *". It is an extension that only counts if no other function can
// be called.
// RUN: lamvil++ -fno-clang -std=c++11 -w %s -o %t && %t | FileCheck %s
// RUN: lamvil++ -fno-clang -std=c++20 -w %s -o %t && %t | FileCheck %s
// RUN: clang++ -std=c++20 -w %s -o %t && %t | FileCheck %s
extern "C" int printf(const char *, ...);
struct FromConst { FromConst(const char *) {} };
struct FromBool { FromBool(bool) {} };
struct FromPlain { FromPlain(char *) {} };
int only(char *) { return 1; }
int only_class(FromPlain) { return 1; }
int conversion(char *) { return 1; }
int conversion(bool) { return 2; }
int wide(wchar_t *) { return 1; }
int wide(const void *) { return 2; }
int user(char *) { return 1; }
int user(FromBool) { return 2; }
int in_constructor(FromPlain) { return 1; }
int in_constructor(...) { return 2; }
int reference(char *&&) { return 1; }
int reference(...) { return 2; }
// The other argument does not make it ambiguous.
int second(char *, int) { return 1; }
int second(const char *, long) { return 2; }
int both(char *, long) { return 1; }
int both(char *, int) { return 2; }
template <class T> int pattern(T *) { return 2; }
int pattern(char *) { return 1; }
struct Index {
  int operator[](char *) { return 1; }
  int operator[](FromConst) { return 2; }
} index;
struct Made {
  int by;
  Made(char *) : by(1) {}
  Made(bool) : by(2) {}
};
int main() {
  // CHECK: 1 1
  printf("%d %d\n", only("s"), only_class("s"));
  // CHECK-NEXT: 2 2 2 2 2
  printf("%d %d %d %d %d\n", conversion("s"), wide(L"s"), user("s"), in_constructor("s"), reference("s"));
  // CHECK-NEXT: 2 2 2 2 2
  printf("%d %d %d %d %d\n", second("s", 1), both("s", 1), pattern("s"), index["s"], Made("s").by);
}
