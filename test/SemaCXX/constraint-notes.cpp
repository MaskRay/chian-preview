// The notes that say why a constraint is not satisfied.
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -fsyntax-only %s > %t 2>&1
// RUN: FileCheck %s --implicit-check-not=note: < %t
template <class T> concept Big = sizeof(T) > 100;
template <class T> concept Small = !Big<T> && sizeof(T) < 2;
template <class T, class U> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;
template <class T, class U> concept Same = same<T, U>;
template <class T> concept Range = requires(T t) {
  t.begin();
  typename T::iterator;
  { t.size() } -> Same<int>;
  requires Big<T>;
};
template <class T> concept Nothrow = requires(T t) { { t.f() } noexcept; };
struct NoIterator { int *begin(); };
struct LongSize : NoIterator { using iterator = int *; long size(); };
struct NotBig : NoIterator { using iterator = int *; int size(); };
struct F { void f(); };
template <Range T> void range(T);
template <class T> requires (Big<T> || Small<T>) void either(T);
template <class T> void clause(T) requires Nothrow<T>;
template <Big T> struct Class {};
template <class T> requires Same<T, long> int variable = 1;
template <class T> struct Member { void m() requires Small<T>; };
int main() {
  range(1);
  // CHECK:      :[[#@LINE-1]]:3: error: no matching function for call to 'range'
  // CHECK-NEXT: :20:25: note: candidate template ignored: constraints not satisfied
  // CHECK-NEXT: :20:11: note: because 'int' does not satisfy 'Range'
  // CHECK-NEXT: :10:5: note: because 't.begin()' would be invalid: member reference base type 'int' is not
  range(NoIterator());
  // CHECK:      :20:25: note: candidate template ignored: constraints not satisfied
  // CHECK-NEXT: :20:11: note: because 'NoIterator' does not satisfy 'Range'
  // CHECK-NEXT: :11:15: note: because 'T::iterator' would be invalid: no type named 'iterator' in 'NoIterator'
  range(LongSize());
  // CHECK:      :20:25: note: candidate template ignored: constraints not satisfied
  // CHECK-NEXT: :20:11: note: because 'LongSize' does not satisfy 'Range'
  // CHECK-NEXT: :12:19: note: because 'Same<long, int>' is not satisfied
  // CHECK-NEXT: :8:44: note: because 'same<T, U>' evaluated to false
  range(NotBig());
  // CHECK:      :20:25: note: candidate template ignored: constraints not satisfied
  // CHECK-NEXT: :20:11: note: because 'NotBig' does not satisfy 'Range'
  // CHECK-NEXT: :13:12: note: because 'NotBig' does not satisfy 'Big'
  // CHECK-NEXT: :4:44: note: because 'sizeof(T) > 100' evaluated to false
  either(1);
  // CHECK:      :21:55: note: candidate template ignored: constraints not satisfied
  // CHECK-NEXT: :21:30: note: because 'int' does not satisfy 'Big'
  // CHECK-NEXT: :4:44: note: because 'sizeof(T) > 100' evaluated to false
  // CHECK-NEXT: :21:40: note: because 'int' does not satisfy 'Small'
  // CHECK-NEXT: :5:57: note: because 'sizeof(T) < 2' evaluated to false
  clause(F());
  // CHECK:      :22:25: note: candidate function template not viable: constraints not satisfied
  // CHECK-NEXT: :22:44: note: because 'F' does not satisfy 'Nothrow'
  // CHECK-NEXT: :15:58: note: because 't.f()' may throw an exception
  Class<int> c;
  // CHECK:      :[[#@LINE-1]]:{{.*}}: error: constraints not satisfied for 'Class<int>'
  // CHECK-NEXT: :23:11: note: because 'int' does not satisfy 'Big'
  // CHECK-NEXT: :4:44: note: because 'sizeof(T) > 100' evaluated to false
  (void)variable<int>;
  // CHECK:      :[[#@LINE-1]]:{{.*}}: error: constraints not satisfied for 'variable<int>'
  // CHECK-NEXT: :24:29: note: because 'Same<int, long>' is not satisfied
  // CHECK-NEXT: :8:44: note: because 'same<T, U>' evaluated to false
  static_assert((Small<char> && Big<char>));
  // CHECK:      :[[#@LINE-1]]:3: error: static assertion failed
  // CHECK-NEXT: :[[#@LINE-2]]:33: note: because 'char' does not satisfy 'Big'
  // CHECK-NEXT: :4:44: note: because 'sizeof(T) > 100' evaluated to false
  static_assert(!Small<char>);
  // CHECK:      :[[#@LINE-1]]:3: error: static assertion failed
  Member<int>().m();
  // CHECK:      :25:{{.*}}: note: candidate function not viable: constraints not satisfied
  // CHECK-NEXT: :25:54: note: because 'int' does not satisfy 'Small'
  // CHECK-NEXT: :5:57: note: because 'sizeof(T) < 2' evaluated to false
}
