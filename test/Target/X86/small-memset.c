// At -O0, memset of a constant byte and at most 64 bytes is no call. The other bytes stay as they are.
// RUN: lamvil -fno-clang -verify -O0 %s -o %t && %t
// RUN: lamvil -fno-clang -O0 -mno-sse -c %s -o %t.o && clang %t.o -o %t && %t
// RUN: llvm-nm %t.o | FileCheck %s --implicit-check-not=memset
// CHECK: main
static unsigned char memory[80];

static int differs(unsigned size, unsigned char byte) {
  int result = 0;
  for (unsigned i = 0; i < 80; i++) {
    result |= memory[i] != (i >= 8 && i < 8 + size ? byte : 0x5c);
    memory[i] = 0x5c;
  }
  return result;
}

#define FILL(size, byte) (__builtin_memset(memory + 8, byte, size), differs(size, byte))
#define SIZES(byte)                                                                                                    \
  (FILL(0, byte) || FILL(1, byte) || FILL(7, byte) || FILL(15, byte) || FILL(16, byte) || FILL(31, byte) || FILL(64, byte))

int main(void) {
  differs(0, 0);
  return SIZES(0) ? 1 : SIZES(0xaa) ? 2 : 0;
}
