// -funsigned-char: "char" is unsigned, and a type apart from "unsigned char" all the same.
// RUN: lamvil -fno-clang -funsigned-char -std=c11 -O2 %s -o %t && %t
// RUN: lamvil++ -fno-clang -funsigned-char -x c++ -c %s -o %t.o && llvm-nm %t.o | FileCheck %s

#ifdef __cplusplus
// CHECK-DAG: T _Z5plainc
void plain(char) {}
// CHECK-DAG: T _Z5plainh
void plain(unsigned char) {}
// CHECK-DAG: T _Z7pointerPc
void pointer(char *) {}
static_assert(char(-1) == 255 && '\xff' == char(255), "");
#else
_Static_assert(_Generic((char)0, unsigned char: 2, signed char: 3, char: 1) == 1, "");
_Static_assert((char)-1 == 255 && '\xff' == 255, "");
#endif

#if '\xff' < 0 || '\1' - 2 < 0 || 'ab' - 30000 > 0
#error the values of characters
#endif

char text[] = "\xff";

int main(void) {
  volatile char c = -1;
  return c != 255 || text[0] != 255 || __CHAR_UNSIGNED__ != 1;
}
