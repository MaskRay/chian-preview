// The declarations of an index with their types.
// RUN: lamvil++ -std=c++20 -print-references=text %s | grep " id " | grep -v ": template-type-param\|: non-type" | sed -E "s/.*[0-9]: (.*): [^:]* from .* id [0-9a-f]+/\1 =/" | FileCheck %s --match-full-lines
namespace n {
// CHECK:      S = ''
// CHECK-NEXT: S = 'S(const T &t, int = N)'
// CHECK-NEXT: ~S = '~S()'
// CHECK-NEXT: operator bool = 'operator bool() const'
template <class T, int N = 3> struct S {
  S(const T &t, int = N);
  ~S();
  operator bool() const;
  // CHECK-NEXT: get = 'const T *get(unsigned i, ...) const'
  // CHECK-NEXT: count = 'int count'
  // CHECK-NEXT: array = 'T *array[N]'
  const T *get(unsigned i, ...) const;
  static inline int count = 1;
  T *array[N];
  // CHECK-NEXT: Ptr = 'typedef T *Ptr'
  // CHECK-NEXT: Fn = 'typedef int (*Fn)(T, char)'
  using Ptr = T *;
  typedef int (*Fn)(T, char);
};
} // namespace n
// Deduced types.
// CHECK-NEXT: object = 'n::S<int> object'
// CHECK-NEXT: pointer = 'const int *pointer'
// CHECK-NEXT: same = 'const int *same'
// CHECK-NEXT: number = 'int number()'
n::S<int> object(1);
const auto *pointer = object.get(0);
decltype(pointer) same;
auto number() { return 1; }
// In templates, types are as in the source.
// CHECK-NEXT: written = 'void written(T t)'
// CHECK-NEXT: t = 'T t'
// CHECK-NEXT: member = 'void (n::S<T>::*member)(T) const'
// CHECK-NEXT: functions = 'T (*const volatile functions[3])(T, int)'
// CHECK-NEXT: of_value = 'decltype(t) of_value'
// CHECK-NEXT: bits = '_BitInt(sizeof(T)) bits'
// CHECK-NEXT: array = 'const volatile T (&array)[2]'
template <class T> void written(T t) {
  void (n::S<T>::*member)(T) const;
  T (*const volatile functions[3])(T, int) = {};
  decltype(t) of_value;
  _BitInt(sizeof(T)) bits;
  extern volatile const T (&array)[2];
}
// CHECK-NEXT: twice = 'U twice(U u)'
// CHECK-NEXT: u = 'U u'
// CHECK-NEXT: result = 'int result'
// CHECK-NEXT: several = 'auto several'
template <class U> U twice(U u) {
  auto result = int(u) + 1;
  auto several = u;
  return result;
}
// CHECK-NEXT: Pair = ''
// CHECK-NEXT: first = 'int first'
// CHECK-NEXT: second = 'n::S<int> *second'
// CHECK-NEXT: main = 'int main()'
// CHECK-NEXT: local = 'const int *&local'
// CHECK-NEXT: lambda = '(lambda) lambda'
// CHECK-NEXT: operator() = 'auto operator()(int i) const'
// CHECK-NEXT: i = 'int i'
struct Pair {
  int first;
  n::S<int> *second;
};
int main() {
  auto &local = pointer;
  auto lambda = [](int i) { return i; };
  // CHECK-NEXT: number_part = 'int number_part'
  // CHECK-NEXT: pointer_part = 'n::S<int, 3> *pointer_part'
  auto [number_part, pointer_part] = Pair();
  return lambda(twice(0)) + twice(1L);
}
