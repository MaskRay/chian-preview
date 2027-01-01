// Why an expression is not constant: the reason is that of this expression, not of an earlier one.
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -fsyntax-only %s 2>&1 | FileCheck %s
constexpr int read(const int *p) { return *p; }
// CHECK: [[#@LINE+1]]:{{.*}} 'null' must be initialized by a constant expression (dereferencing a null pointer)
constexpr int null = read(nullptr);
// CHECK: [[#@LINE+1]]:{{.*}} 'shifted' {{.*}} (shift count 40 for a type of 32 bits)
constexpr int shifted = 1 << 40;
// CHECK: [[#@LINE+1]]:{{.*}} 'divided' {{.*}} (division by zero)
constexpr int divided = 1 / 0;
// CHECK: [[#@LINE+1]]:{{.*}} 'leaked' {{.*}} (allocated memory that is not freed)
constexpr const int *leaked = new int(1);
// CHECK: [[#@LINE+2]]:{{.*}} 'changed' {{.*}} (read of a variable that is no constant: 'variable')
int variable;
constexpr int changed = variable;
// CHECK: [[#@LINE+1]]:{{.*}} static assertion {{.*}} (shift count -1 for a type of 32 bits)
static_assert(1 << -1);
// CHECK: [[#@LINE+1]]:{{.*}} 'overflowed' {{.*}} (overflow of a signed number)
constexpr int overflowed = (-2147483647 - 1) / -1;

// Notes show where a function fails, and the calls that led there.
// CHECK:      [[#@LINE+5]]:{{.*}} 'called' {{.*}} (dereferencing a null pointer)
// CHECK-NEXT: :3:43: note: dereferencing a null pointer
// CHECK-NEXT: :[[#@LINE+1]]:63: note: in call to 'read'
template <class T> constexpr T twice(const T *p) { return 2 * read(p); }
// CHECK-NEXT: :[[#@LINE+1]]:24: note: in call to 'twice'
constexpr int called = twice<int>(nullptr);
constexpr int countdown(int n) { return n ? countdown(n - 1) : 1 / n; }
// CHECK:         [[#@LINE+5]]:{{.*}} static assertion {{.*}} (division by zero)
// CHECK-NEXT:    note: division by zero
// CHECK-COUNT-5: note: in call to 'countdown'
// CHECK-NEXT:    note: (skipping 1 calls in backtrace)
// CHECK-COUNT-5: note: in call to 'countdown'
static_assert(countdown(10));
struct Reciprocal {
  int value;
  constexpr Reciprocal(int n) : value(1 / n) {}
  constexpr operator int() const { return 1 / value; }
};
// CHECK:      [[#@LINE+3]]:{{.*}} 'zero' {{.*}} (division by zero)
// CHECK-NEXT: note: division by zero
// CHECK-NEXT: :[[#@LINE+1]]:22: note: in call to 'Reciprocal::Reciprocal'
constexpr Reciprocal zero(0);
// CHECK:      [[#@LINE+3]]:{{.*}} 'converted' {{.*}} (division by zero)
// CHECK-NEXT: note: division by zero
// CHECK-NEXT: :[[#@LINE+1]]:{{.*}}: note: in call to 'Reciprocal::operator int'
constexpr int converted = Reciprocal(2);
