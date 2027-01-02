// A variable of the file in rsp, which is also an operand of inline assembly that calls a function.
// RUN: lamvil -fno-clang -verify -O0 %s -o %t && %t
// RUN: lamvil -fno-clang -verify -O2 %s -o %t && %t
// RUN: lamvil -fno-clang -O2 -stats -S %s -o - 2>&1 | FileCheck %s --implicit-check-not=select: --implicit-check-not=encode:
register unsigned long sp asm("rsp");
register char *pointer asm("rsp");
void abort(void);

// CHECK:      read:
// CHECK:      mov rax, rsp
__attribute__((noinline)) unsigned long read(void) { return sp; }

// The operand keeps its number, and the red zone is not used.
// CHECK:      call_it:
// CHECK:      sub rsp
// CHECK:      call rcx
long callee(long);
asm(".text\ncallee: push %rax\nmovq $0, (%rsp)\npop %rax\nlea 1(%rdi), %rax\nret");
__attribute__((noinline)) long call_it(long x) {
  volatile long kept[4] = {x, x, x, x};
  long r, at;
  asm("call *%5\nmov %1, %2" : "=a"(r), "+r"(sp), "=r"(at), "+D"(x) : "0"(0L), "c"(callee) : "memory");
  if (at != sp || kept[0] + kept[1] + kept[2] + kept[3] != 4 * kept[0])
    abort();
  return r;
}

int main(void) {
  char local;
  long distance = &local - pointer;
  long copy;
  asm("mov %1, %0" : "=r"(copy) : "r"(sp));
  if (distance < 0 || distance > 4096 || copy != sp || read() >= sp || sp - read() > 4096 || call_it(41) != 42)
    abort();
  return 0;
}
