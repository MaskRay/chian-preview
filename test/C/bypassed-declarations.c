// A variable has lifetime markers, so that others can share its stack slot, unless a jump passes its declaration.
// RUN: lamvil -fno-clang -w -O1 -S -emit-llvm %s -o - | FileCheck %s
void use(void *);
int test(void);

// CHECK-LABEL: @label_behind_all(
// CHECK-COUNT-3: call void @llvm.lifetime.start
// CHECK: ret
int label_behind_all(void) {
  int r[4];
  use(r);
  if (test()) {
    int x[4];
    use(x);
    goto out;
  }
  {
    int y[4];
    use(y);
  }
out:
  return r[0];
}

// Only y and z are passed.
// CHECK-LABEL: @forward(
// CHECK: call void @llvm.lifetime.start
// CHECK-NOT: call void @llvm.lifetime.start
// CHECK: ret
int forward(void) {
  int x[4];
  use(x);
  if (test())
    goto in;
  int y[4];
  use(y);
  {
    int z[4];
  in:
    use(z);
  }
  use(y);
  return 0;
}

// CHECK-LABEL: @asm_goto(
// CHECK-NOT: call void @llvm.lifetime.start
// CHECK: ret
int asm_goto(void) {
  asm goto("" : : : : out);
  int x[4];
  use(x);
out:
  use(x);
  return 0;
}

// The declaration of y is behind the last case.
// CHECK-LABEL: @cases(
// CHECK: call void @llvm.lifetime.start
// CHECK-NOT: call void @llvm.lifetime.start
// CHECK: ret
int cases(int n) {
  switch (n) {
    int x[4];
  case 1:
    use(x);
    int y[4];
    use(y);
  }
  return 0;
}

// CHECK-LABEL: @back_into_block(
// CHECK-NOT: call void @llvm.lifetime.start
// CHECK: ret
int back_into_block(void) {
  {
    int x[4];
  in:
    use(x);
  }
  if (test())
    goto in;
  return 0;
}

// CHECK-LABEL: @back_to_block_around(
// CHECK: call void @llvm.lifetime.start
// CHECK: ret
int back_to_block_around(void) {
again:;
  {
    int x[4];
    use(x);
    if (test())
      goto again;
  }
  return 0;
}

// CHECK-LABEL: @computed(
// CHECK-NOT: call void @llvm.lifetime.start
// CHECK: ret
int computed(int n) {
  static void *const labels[] = {&&a, &&b};
  goto *labels[n];
a:;
  int x[4];
  use(x);
b:
  use(x);
  return 0;
}
