// An explicit specialization of what has an instance already: lib/Parse accepts it.
// RUN: not lamvil++ -fno-clang -fnew-frontend -fsyntax-only %s 2>&1 | FileCheck %s
template <class T> int before(T) { return 1; }
template <> int before(int) { return 2; }
template <class T> struct List {
  void insert() {}
  void clear() {}
};
template <> void List<int>::insert() {}
template struct List<int>;
int use() { return before(1) + before(2L); }
template <class T> int unevaluated(T) { return 1; }
using Size = decltype(unevaluated(1));
template <> int unevaluated(int) { return 2; }
// CHECK: [[#@LINE+1]]:29: error: explicit specialization of 'clear' after instantiation
template <> void List<int>::clear() {}
// CHECK-NOT: error:
