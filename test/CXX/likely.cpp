// [[likely]], [[unlikely]] and __builtin_expect determine which successor of a branch is the fall-through and which
// calls are inlined.
// RUN: lamvil++ -fno-clang -O2 -c %s -o %t.o && llvm-objdump -dr --no-show-raw-insn %t.o | FileCheck %s
void often();
void rare();

// CHECK-LABEL: <_Z8unlikelyi>:
// CHECK:         _Z5oftenv
// CHECK:         _Z4rarev
void unlikely(int x) {
  if (x) [[unlikely]]
    rare();
  else
    often();
}

// CHECK-LABEL: <_Z11likely_elsei>:
// CHECK:         _Z5oftenv
// CHECK:         _Z4rarev
void likely_else(int x) {
  if (x)
    rare();
  else [[__likely__]] {
    often();
  }
}

// CHECK-LABEL: <_Z8unlikelyii>:
// CHECK:         _Z5oftenv
// CHECK:         _Z4rarev
void unlikely(int x, int y) {
  if (x && !y) [[unlikely]]
    rare();
  else
    often();
}

// The attributes on both substatements contradict each other and have no effect.
// CHECK-LABEL: <_Z10contradicti>:
// CHECK:         _Z4rarev
// CHECK:         _Z5oftenv
void contradict(int x) {
  if (x) [[unlikely]]
    rare();
  else [[unlikely]]
    often();
}

// The call in the unlikely branch is not inlined, so `push` is small enough to be inlined into its callers.
template <int N> void grow(int *p) {
  for (int i = 0; i != p[1]; ++i)
    p[i + 2] = p[i] * N + p[i + 1];
  rare();
  p[1] *= 2;
  often();
}
template <int N> void push(int *p, int x) {
  if (__builtin_expect(p[0] == p[1], 0))
    grow<N>(p);
  p[++p[0]] = x;
}

// CHECK-LABEL: <_Z6pushesPi>:
// CHECK-NOT:     _Z4push
// CHECK:         _Z4growILi3EEvPi
// CHECK-NOT:     _Z4push
// CHECK:         _Z4growILi3EEvPi
// CHECK-NOT:     _Z4push
void pushes(int *p) {
  push<3>(p, 1);
  push<3>(p, 2);
}
void fill(int *p) { grow<3>(p); }

// The hint changes no code. The value of the call is that of the argument as a long.
// CHECK-LABEL: <_Z13unpredictablei>:
// CHECK:         _Z5oftenv
// CHECK:         _Z4rarev
long unpredictable(int x) {
  static_assert(__is_same(decltype(__builtin_unpredictable(x)), long));
  if (__builtin_unpredictable(x > 3))
    often();
  else
    rare();
  return __builtin_unpredictable(x);
}
