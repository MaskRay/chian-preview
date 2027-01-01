// A variable that names the stack pointer, as current_stack_pointer of the Linux kernel. It is no object.
// RUN: lamvil -fno-clang -target x86_64-linux -c -g %s -o %t.o && llvm-nm %t.o | FileCheck %s
// RUN: seq 7 | xargs -I{} sh -c 'lamvil -fno-clang -target x86_64-linux -DERRORS={} -fsyntax-only %s 2>&1 | grep error:' | FileCheck %s --check-prefix=ERR
// CHECK-NOT: {{sp|current}}
// CHECK: T size
// CHECK-NOT: {{sp|current}}
#if ERRORS != 1 && ERRORS != 2
register unsigned long current_stack_pointer asm("rsp");
register unsigned long current_stack_pointer asm("rsp");
#endif
register void *pointer asm("rsp");
__typeof__(pointer) size(void) { return (void *)sizeof pointer; }
#if ERRORS == 1
register int narrow asm("rsp"); // ERR: variable in a register is not supported
#elif ERRORS == 2
extern unsigned long current_stack_pointer;
register unsigned long current_stack_pointer asm("rsp"); // ERR-NEXT: variable in a register is not supported
#elif ERRORS == 3
register unsigned long other asm("rbx"); // ERR-NEXT: variable in a register is not supported
#elif ERRORS == 4
register unsigned long initialized asm("rsp") = 1; // ERR-NEXT: variable in a register is not supported
#elif ERRORS == 5
unsigned long *address(void) { return &current_stack_pointer; } // ERR-NEXT: address of register variable requested
#elif ERRORS == 6
register double number asm("rsp"); // ERR-NEXT: variable in a register is not supported
#elif ERRORS == 7
// Not a symbol with the name "rsp".
unsigned long read(void) { return current_stack_pointer; } // ERR-NEXT: variable in a register is not supported
#endif
