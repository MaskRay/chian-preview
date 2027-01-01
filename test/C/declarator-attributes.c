// The attributes behind a declarator with parentheses are about what it declares.
// RUN: lamvil -fno-clang -emit-llvm %s -o - | FileCheck %s
// RUN: not lamvil -fno-clang -DMS -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=MS

static void f(void) {}
void (*const table[])(void) __attribute__((section(".init_array"))) = {f};
void (*weak_pointer)(void) __attribute__((weak, visibility("hidden")));
void (in_parentheses)(void) __attribute__((weak));
void (in_parentheses)(void) {}
void (*returns_pointer(void))(int) __attribute__((weak));
void (*returns_pointer(void))(int) { return 0; }
typedef void (*Aligned)(void) __attribute__((aligned(64)));
Aligned aligned;
#ifdef MS
// MS: attribute 'regcall' is not supported yet
void (*ms)(int) __attribute__((regcall));
#endif

// CHECK-DAG: @table = {{.*}}, section ".init_array"
// CHECK-DAG: @weak_pointer = weak {{.*}}hidden global
// CHECK-DAG: @aligned = {{.*}}, align 64
// CHECK-DAG: define weak {{.*}}@in_parentheses(
// CHECK-DAG: define weak {{.*}}@returns_pointer(
