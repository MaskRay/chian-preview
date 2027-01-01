// Why an expression is not constant: the reason is that of this expression, not of an earlier one.
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -fsyntax-only %s 2>&1 | FileCheck %s
constexpr int read(const int *p) { return *p; }
// CHECK: [[#@LINE+1]]:{{.*}} 'null' must be initialized by a constant expression (dereferencing a null pointer)
constexpr int null = read(nullptr);
// CHECK: [[#@LINE+1]]:{{.*}} 'shifted' {{.*}} (undefined arithmetic)
constexpr int shifted = 1 << 40;
// CHECK: [[#@LINE+1]]:{{.*}} 'divided' {{.*}} (division by zero)
constexpr int divided = 1 / 0;
// CHECK: [[#@LINE+1]]:{{.*}} 'leaked' {{.*}} (allocated memory that is not freed)
constexpr const int *leaked = new int(1);
// CHECK: [[#@LINE+2]]:{{.*}} 'changed' {{.*}} (read of a variable that is no constant: 'variable')
int variable;
constexpr int changed = variable;
// CHECK: [[#@LINE+1]]:{{.*}} static assertion {{.*}} (undefined arithmetic)
static_assert(1 << 40);
