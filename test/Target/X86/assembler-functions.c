// Functions in assembler outside of C functions have the symbols that clang gives them, and run.
// RUN: lamvil -w -fno-clang -c %s -o %t.o && llvm-readelf -sW %t.o | FileCheck %s
// RUN: lamvil -w -fno-clang %s -o %t && %t | FileCheck %s --check-prefix=OUT
// RUN: lamvil -w -fno-clang -O2 %s -o %t && %t | FileCheck %s --check-prefix=OUT
// CHECK-DAG: 10 FUNC GLOBAL HIDDEN [[#]] call_with
// CHECK-DAG: {{[1-9a-f]0 +[0-9]+}} FUNC GLOBAL DEFAULT [[#]] sum_to
// CHECK-DAG: 0 NOTYPE LOCAL DEFAULT [[#]] local_helper
// CHECK-DAG: 0 NOTYPE GLOBAL DEFAULT [[#]] twice
// CHECK-DAG: 0000000000000008 4 OBJECT LOCAL DEFAULT [[#]] factor
// CHECK-DAG: 0 NOTYPE WEAK DEFAULT [[#]] weak_one
// CHECK-DAG: 0 NOTYPE GLOBAL DEFAULT [[#]] one_line
// CHECK-NOT: .Ldone
// OUT:      15 5050 0 19
// OUT-NEXT: 1
// OUT-NEXT: in C
int printf(const char *, ...), puts(const char *);
// A call that keeps rbx, local labels and alignment, a local function and its data, and a tail call from a section.
int call_with(int (*f)(int), int x), sum_to(int n), twice(int x), weak_one(void), one_line(void);
static __attribute__((used)) int from_c(int x) { return 3 * x; }
__asm__(".globl call_with\n"
        ".type call_with @function\n"
        ".hidden call_with\n"
        "call_with:\n"
        "  pushq %rbx\n"
        "  movq %rdi, %rbx\n"
        "  movl %esi, %edi\n"
        "  call *%rbx\n"
        "  popq %rbx\n"
        "  ret\n"
        ".size call_with, .-call_with\n");
__asm__(".p2align 4,,15\n"
        ".globl sum_to\n"
        ".type sum_to, @function\n"
        "sum_to:\n"
        "  xorl %eax, %eax   # the sum\n"
        "  testl %edi, %edi\n"
        "  jle .Ldone\n"
        "1: addl %edi, %eax\n"
        "  decl %edi\n"
        "  jnz 1b\n"
        "  jmp 2f\n"
        "  .align 16\n"
        "2: jmp .Ldone\n"
        ".Ldone: ret\n"
        ".size sum_to, . - sum_to\n"
        "local_helper: call from_c; ret\n"
        ".globl twice\n"
        "twice: subq $8, %rsp; call local_helper; addl factor(%rip), %eax; addq $8, %rsp; ret\n"
        ".data\n.byte 1\n.balign 8\nfactor: .long 7\n.size factor, 4\n.type factor, @object\n"
        ".text\n.weak weak_one\nweak_one:\n  movl $1, %eax\n  ret");
__asm__(".globl one_line");
__asm__(".pushsection .text.cold,\"ax\",@progbits\none_line: jmp puts_it@PLT\n.popsection");
int puts_it(void) { return puts("in C"); }
int main(void) {
  printf("%d %d %d %d\n", call_with(from_c, 5), sum_to(100), sum_to(-1), twice(4));
  printf("%d\n", weak_one());
  return one_line() < 0;
}
