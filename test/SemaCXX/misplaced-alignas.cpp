// alignas where a declaration has no object or class
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
typedef int T4 alignas(4); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
alignas(8) void falign(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
alignas(8) void falign2() {} // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
void falign3 alignas(8)(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
using T5 alignas(8) = int; // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
alignas(8) typedef int T6; // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
enum alignas(16) En { en1 }; // expected-error {{'alignas' attribute cannot be applied to an enumeration}}
void par(alignas(8) int p, int q alignas(8)) { // expected-error 2 {{'alignas' attribute cannot be applied to a function parameter}}
  try {
  } catch (alignas(8) int q) { // expected-error {{'alignas' attribute cannot be applied to a 'catch' variable}}
  }
  alignas(8) int v;
  int w alignas(16), y;
  alignas(8) typedef int T7; // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
  for (alignas(8) int i = 0; i;) {
  }
  auto l = [](alignas(8) int x) {}; // expected-error {{'alignas' attribute cannot be applied to a function parameter}}
}
struct alignas(8) Bf {
  alignas(8) int b : 3; // expected-error {{'alignas' attribute cannot be applied to a bit-field}}
  int c alignas(8) : 3; // expected-error {{'alignas' attribute cannot be applied to a bit-field}}
  alignas(8) int d;
  alignas(8) void m(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
  alignas(8) static int s;
  alignas(8) int e, f : 2; // expected-error {{'alignas' attribute cannot be applied to a bit-field}}
  enum alignas(8) E : int; // expected-error {{'alignas' attribute cannot be applied to an enumeration}}
  using T5 alignas(8) = int; // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
  alignas(8) Bf(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
};
template <class T> alignas(8) void tf(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
template <class T> alignas(8) int tv;
template <class T> struct alignas(8) TS {
  alignas(8) void m(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
  alignas(T) int k;
  alignas(T) void n(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
};
template <class T> using T8 alignas(8) = int; // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
int (*fp)(alignas(8) int); // expected-error {{'alignas' attribute cannot be applied to a function parameter}}
