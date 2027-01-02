// Assembler outside of functions changes symbols as with clang.
// RUN: lamvil -fno-clang -O1 -c %s -o %t.o && clang -w -O1 -c %s -o %t.ref.o
// RUN: llvm-nm %t.ref.o | cut -c18- | sort > %t.expected && llvm-nm %t.o | cut -c18- | sort | diff %t.expected -
// RUN: llvm-readelf -sW %t.o | FileCheck %s
// RUN: llvm-objdump -dr %t.o | FileCheck %s --check-prefix=CALL
// RUN: echo 'void f(void) {} __asm__(".local f");' | not lamvil -fno-clang -c -xc - -o /dev/null 2>&1 | grep "directive '.local'"
// CHECK-DAG: FUNC GLOBAL DEFAULT [[#]] old_f
// CHECK-DAG: FUNC GLOBAL DEFAULT [[#]] f@V1
// CHECK-DAG: FUNC GLOBAL DEFAULT [[#]] f@@V2
// CHECK-DAG: FUNC GLOBAL HIDDEN [[#]] hid
// CHECK-DAG: FUNC GLOBAL PROTECTED [[#]] call
// CHECK-DAG: FUNC GLOBAL DEFAULT [[#]] was_static
// CHECK-DAG: FUNC GLOBAL DEFAULT [[#]] data
// CHECK-DAG: IFUNC GLOBAL DEFAULT [[#]] resolver
// CHECK-DAG: NOTYPE GLOBAL HIDDEN UND hidden_ext
// CHECK-DAG: NOTYPE WEAK DEFAULT UND weak_ext
// CHECK-DAG: 4 OBJECT LOCAL DEFAULT [[#]] btf_id
// CHECK-DAG: FUNC LOCAL DEFAULT [[#]] helper
// CALL: R_X86_64_PLT32 memcpy@GLIBC_2.2.5-0x4
int old_f(int x) { return x + 1; }
int new_f(int x) { return x + 2; }
__asm__(".symver old_f,f@V1");
__asm__(".symver new_f, f@@V2");
extern int ext(int), weak_ext(int), hidden_ext(void);
__asm__(".symver ext,memcpy@GLIBC_2.2.5");
int call(int x) { return ext(x) + old_f(x) + (weak_ext ? weak_ext(x) : 0) + hidden_ext(); }
int hid(void) { return 1; }
static __attribute__((used)) int was_static(void) { return 1; }
__asm__(".hidden hid, hidden_ext\n.protected call; .weak weak_ext; .globl was_static, hid");
static int old_target(int x) { return x; }
__attribute__((used)) int (*resolver(void))(int) { return old_target; }
int data[2] = {1, 2};
__asm__(".type data, @function; .type resolver,%gnu_indirect_function");
// As BTF_ID() of Linux.
__asm__(".pushsection .ids,\"a\"; .local btf_id; .type btf_id, STT_OBJECT; .size btf_id, 4; btf_id: .zero 4; .popsection;");
extern const int btf_id;
const int *id(void) { return &btf_id; }
__asm__("helper: ret; .local helper; .type helper, STT_FUNC");
