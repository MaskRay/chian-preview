// Functions and variables that nothing refers to after the optimizations are not in the object, although the initializer
// of another dead variable refers to them. So references to functions that do not exist go.
// RUN: lamvil -fno-clang -verify -O2 -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --implicit-check-not=dead --implicit-check-not=missing
// RUN: lamvil -fno-clang -verify -O2 -g -c %s -o %t.g.o && llvm-nm %t.g.o | FileCheck %s --implicit-check-not=dead --implicit-check-not=missing && llvm-dwarfdump --verify %t.g.o
// CHECK-DAG: {{[tT]}} called
// CHECK-DAG: D exported
// CHECK-DAG: T external
// CHECK-DAG: t indirect
// CHECK-DAG: d reached
// CHECK-DAG: t start
// CHECK-DAG: t used
// CHECK-DAG: d used_table
int missing(int);
struct Ops { int (*f)(int); const struct Ops *next; };
#define NOINLINE __attribute__((noinline))

static int dead_function(int i) { return missing(i); }
static const struct Ops dead_ops, dead_cycle = {dead_function, &dead_ops}, dead_ops = {dead_function, &dead_cycle};
static inline int ignore(const struct Ops *ops) { return -95; }
int external(void) { return ignore(&dead_ops); }

static NOINLINE int indirect(int i) { return i + 1; }
static struct Ops reached = {indirect};
struct Ops exported = {0, &reached};
static NOINLINE int called(struct Ops *ops) { return ops->f(1); }
int call(void) { return called(&reached); }

static int used(int i) { return i; }
__attribute__((used)) static const struct Ops used_table = {used};
__attribute__((constructor)) static void start(void) { exported.next = 0; }

// A function that is only passed to an inlined one is inlined itself.
static int dead_compare(const int *a, const int *b) { return *a - *b; }
static inline int apply(int (*f)(const int *, const int *), int *a) { return f(a, a + 1); }
int passes_function(int *a) { return apply(dead_compare, a); }
