// Slots whose lifetimes do not overlap share memory at -O2.
// RUN: clang++ -w -std=c++20 %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil++ -w -fno-clang -verify -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
// RUN: llvm-objdump -d --no-show-raw-insn %t.O2 | FileCheck %s
#include <cstdio>

struct Buffer {
  char bytes[1000];
};
[[gnu::noinline]] void fill(Buffer &b, int x) {
  for (char &c : b.bytes)
    c = char(x++);
}
[[gnu::noinline]] int sum(const Buffer &b) {
  int s = 0;
  for (char c : b.bytes)
    s = s * 3 + c;
  return s;
}
static int use(int x) {
  Buffer b;
  fill(b, x);
  return sum(b);
}

// Arms of a branch, and one behind the other.
// CHECK-LABEL: <branches>:
// CHECK: subq $0x3{{[ef].}}, %rsp
extern "C" [[gnu::noinline]] int branches(int x) {
  int s = x & 1 ? use(x) : use(x + 5) * 3;
  return s + use(s);
}

// The larger one is first. The smaller one needs more alignment.
// CHECK-LABEL: <sizes>:
// CHECK: subq $0x3{{[ef].}}, %rsp
extern "C" [[gnu::noinline]] int sizes(int x) {
  int s = 0;
  {
    alignas(16) char small[100];
    for (int i = 0; i != 100; ++i)
      small[i] = i ^ x;
    printf("%d %.3s\n", int(reinterpret_cast<__UINTPTR_TYPE__>(small) % 16), &small[48]);
  }
  return use(x);
}

// Both live at the call of sum().
// CHECK-LABEL: <overlap>:
// CHECK: subq $0x7{{[de].}}, %rsp
extern "C" [[gnu::noinline]] int overlap(int x) {
  Buffer a;
  fill(a, x);
  int s = use(x + 1);
  return s + sum(a);
}

// `last` keeps what an earlier round wrote, while the slot of use() begins again in each one.
// CHECK-LABEL: <loop>:
// CHECK: subq $0x7{{[de].}}, %rsp
extern "C" [[gnu::noinline]] int loop(int n) {
  int s = 0;
  Buffer last;
  for (int i = 0; i != n; ++i) {
    if (i == 1)
      fill(last, i);
    s += use(i);
  }
  return s + sum(last);
}

// A handler runs after the slots of the block that it belongs to.
// CHECK-LABEL: <handler>:
// CHECK: subq $0x3{{[ef].}}, %rsp
struct Guard {
  Buffer b;
  Guard(int x) { fill(b, x); }
  ~Guard() { printf("%d\n", sum(b)); }
};
[[gnu::noinline]] void raise(int x) {
  if (x & 1)
    throw x;
}
extern "C" [[gnu::noinline]] int handler(int x) {
  try {
    Guard g(x);
    raise(x);
  } catch (int y) {
    return use(y + 7);
  }
  return use(x);
}

int main() {
  for (int x = 1; x != 5; ++x)
    printf("%d %d %d %d %d\n", branches(x), sizes(x), overlap(x), loop(x + 1), handler(x));
}
