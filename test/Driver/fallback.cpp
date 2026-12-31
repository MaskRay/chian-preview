// What the passes cannot take goes to LLVM, with always_inline functions still
// inlined: @only_inlined has no definition elsewhere.
// RUN: lamvil++ -std=c++20 -O0 -fclang -stats %s -o %t0 2>&1 | FileCheck %s && %t0
// RUN: lamvil++ -std=c++20 -O2 -fclang -stats %s -o %t2 2>&1 | FileCheck %s && %t2
// CHECK: stats	functions	{{[1-9]}}
// CHECK: stats	passes: address of a block	1

// Of clang's front end the passes take no coroutine: the whole file goes to LLVM.
// RUN: lamvil++ -std=c++20 -DCORO -fclang -O2 -stats %s -o %t3 2>&1 | FileCheck %s --check-prefix=CORO && %t3
// RUN: not lamvil++ -std=c++20 -DCORO -fclang -emit-llvm %s -o %t.ll 2>&1 | FileCheck %s --check-prefix=ERROR
// CORO: stats	file: coroutine	1
// ERROR: error: the file needs a feature that is not supported yet

// lamvil's own front end sends what it does not support to clang, too.
// RUN: lamvil++ -DABI -O0 -stats %s -o %t4 2>&1 | FileCheck %s --check-prefix=ABI && %t4
// RUN: not lamvil++ -DABI -fno-clang -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=NONE
// ABI: stats	front end: attribute 'ms_abi'	1
// NONE: attribute 'ms_abi' is not supported yet
// Also if the parameter of the template has no type of its own.
// RUN: not lamvil++ -std=c++20 -DUNION -fno-clang -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=UNION
// UNION: template argument with a value of this type is not supported yet
// RUN: lamvil++ -DBITINT -stats %s -o %t5 2>&1 | FileCheck %s --check-prefix=BITINT && %t5
// BITINT: stats	front end: '_BitInt'	1
// RUN: echo 'int main(void) { return 5uwb - 5; }' | lamvil -std=c23 -xc - -o %t6 && %t6
// Nor is it a failed substitution.
// RUN: not lamvil++ -std=c++20 -DREQUIRES -fno-clang -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=UNION
// RUN: not lamvil++ -DDECLTYPE -fno-clang -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=NO-BITINT
// NO-BITINT: '_BitInt' is not supported yet
// A template that nothing uses needs no support for it.
// RUN: lamvil++ -DUNUSED_BITINT -fno-clang -c %s -o /dev/null

extern inline __attribute__((gnu_inline, always_inline)) int only_inlined(int x) { return x + 1; }

__attribute__((noinline)) int computed_goto(int n) {
  static void *const targets[] = {&&a, &&b};
  goto *targets[n];
a:
  return only_inlined(0);
b:
  return 5;
}

struct Error {
  int value;
};
__attribute__((noinline)) void thrower(int n) {
  if (n)
    throw Error{n};
}

#ifdef ABI
__attribute__((ms_abi)) int other_abi(int x) { return x; }
#endif

#ifdef UNION
union Number { int i; float f; };
struct Member { int Number::*p; };
template <auto> struct Of {};
Of<Member{&Number::i}> of;
#endif

#ifdef CORO
#include <coroutine>
struct Task {
  struct promise_type {
    Task get_return_object() { return {}; }
    std::suspend_never initial_suspend() { return {}; }
    std::suspend_never final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {}
  };
};
Task task(int &x) {
  x = 1;
  co_return;
}
#else
void task(int &x) { x = 1; }
#endif
#ifdef BITINT
unsigned _BitInt(9) bits = (unsigned _BitInt(9))-1;
template <int N> int size(_BitInt(N) = 0) { return N; }
int bit_int = size<17>();
#endif
#ifdef REQUIRES
union Number { int i; float f; };
struct Member { int Number::*p; };
template <Member> struct With;
template <class T> concept HasNumber = requires { typename With<Member{T(&Number::i)}>; };
static_assert(!HasNumber<int Number::*>);
#endif
#ifdef DECLTYPE
template <class T> auto chosen(T x) -> decltype((_BitInt(9))x) { return 1; }
long chosen(...) { return 0; }
long l = chosen(1);
#endif
#ifdef UNUSED_BITINT
template <int N> unsigned low(unsigned x) { return static_cast<unsigned _BitInt(N)>(x); }
#endif

int main() {
  int x = 0;
  task(x);
  try {
    thrower(3);
  } catch (Error &e) {
    x += e.value;
  }
  return !(x == 4 && computed_goto(0) == 1 && computed_goto(1) == 5);
}
