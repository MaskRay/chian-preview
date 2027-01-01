// The output of -S assembles to what -c writes, and can be edited.
// RUN: rm -rf %t && mkdir %t && cd %t && cp %s a.cpp
// RUN: lamvil++ -fno-clang -O2 -g -S a.cpp && FileCheck %s < a.s && lamvil++ -fno-clang -O2 -g -c a.cpp -o a.o && clang -c a.s -o b.o
// Nops in padding can differ.
// RUN: llvm-objdump -dr --no-show-raw-insn a.o | sed '/nop/d;1,3d' > a.dis && llvm-objdump -dr --no-show-raw-insn b.o | sed '/nop/d;1,3d' | diff a.dis -
// RUN: llvm-nm -S a.o | grep -v ' \.L' > a.nm && llvm-nm -S b.o | grep -v ' \.L' | diff a.nm - && llvm-dwarfdump --verify b.o
// RUN: lamvil++ a.o -o a && ./a > a.out && FileCheck %s --check-prefix=OUT < a.out
// Each label moves: those of jumps, calls that throw, jump tables and frames.
// RUN: sed '/call .*__tls_get_addr/!s/^.*call .*/nop\nnop\nnop\n&/' a.s > c.s && lamvil++ c.s -o c && ./c | diff a.out -
// RUN: lamvil++ -fno-clang -O0 -fPIC -ffunction-sections -S a.cpp -o d.s && sed '/call .*__tls_get_addr/!s/^.*call .*/nop\n&/' d.s > e.s && lamvil++ e.s -o e && ./e | diff a.out -
// A function of 16 bytes ends before the label of the next one.
// RUN: echo 'void f(int, int) __attribute__((noreturn)); void a(void) { f(1, 2); } void b(void) { f(2, 1); }' > l.c
// RUN: lamvil -fno-clang -O2 -S l.c -o - | FileCheck %s --check-prefix=LABEL
// LABEL:      call "f"@PLT
// LABEL-NEXT: .size a, .-"a"
// LABEL-NEXT: .cfi_endproc
// LABEL:      {{^}}b:
// Two local symbols can have one name in an object, but not in assembly.
// RUN: echo 'int f(void) { { static int s; ++s; } { static int s = 2; return ++s; } }' > n.c
// RUN: lamvil -fno-clang -S n.c && clang -c n.s && llvm-nm n.o | grep -c 'f\.s' | grep 2
// Both name the source without its directory, in a symbol of type FILE.
// RUN: lamvil -fno-clang -S %t/n.c && clang -c n.s && lamvil -fno-clang -c %t/n.c -o n2.o && llvm-readelf -s n.o n2.o | grep -c ' FILE .* n\.c$' | grep 2
// A file without functions has a line table, as .debug_info refers to its files.
// RUN: echo 'int x;' > v.c && lamvil -fno-clang -g -S v.c && clang -c v.s && llvm-dwarfdump v.o | grep 'DW_AT_decl_file.*v\.c'
extern "C" int printf(const char *, ...);

// OUT: ~parse caught 5
// OUT: 1059 10
// The names of registers and operators are symbols only in quotes.
// CHECK:      .file 0 "{{.*}}" "a.cpp"
// CHECK:      .globl _Z5parsei
// CHECK:      .cfi_personality 155,
// CHECK:      .loc 0 [[#@LINE+6]] {{.*}} prologue_end
// CHECK:      call "__cxa_throw"@PLT
// CHECK:      .size _Z5parsei, .-"_Z5parsei"
struct Scope { const char *name; ~Scope() { printf("~%s ", name); } };
__attribute__((noinline)) int parse(int n) {
  Scope s{"parse"};
  if (n > 4)
    throw n;
  return n;
}

// CHECK:      offset:
// CHECK:      add eax, dword ptr [rip + "rax"]
extern "C" {
int rax = 3, st[4] = {1, 2, 3, 4};
__attribute__((noinline)) int offset(int byte) { return byte + rax; }
}
int (*volatile pointer)(int) = offset;

// CHECK:      movsxd
// CHECK:      jmp r
// CHECK-NEXT: .LBB[[#]]_[[#]]:
thread_local int depth = 7;
__attribute__((noinline)) int select(int n) {
  switch (n) {
  case 0: return st[1];
  case 1: return depth;
  case 2: return parse(n);
  case 3: return 9;
  case 4: throw n;
  case 5: return n * 3;
  }
  return 20;
}

// The bytes of vaddps, which -S does not know. A pop cannot have a lock prefix.
// CHECK:      .byte 0xf0
// CHECK-NEXT: pop rax
// CHECK:      lock add dword ptr [rdi], 1
void encoded(int *p) {
  asm(".byte 0xc5, 0xf0, 0x58, 0xc2");
  __atomic_fetch_add(p, 1, 5);
}

// CHECK:      .section .rodata
// CHECK:      .long .LBB[[#]]_[[#]]-.Ltmp[[#]]
// CHECK:      .section .gcc_except_table
// CHECK:      .uleb128 .Lttbase
int main() {
  try {
    parse(5);
  } catch (int n) {
    printf("caught %d\n", n);
  }
  int sum = 0;
  for (int i = 0; i != 7; ++i)
    try {
      sum += select(i);
    } catch (int n) {
      sum += 1000 + n;
    }
  printf("%d ", sum);
  printf("%d\n", pointer(7));
}
