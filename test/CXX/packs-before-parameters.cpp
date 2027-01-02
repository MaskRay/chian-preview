// A function parameter pack in front of other parameters has the elements that are written or known from earlier
// arguments. Also if nothing is deduced from its pattern, the next parameter is matched with the argument behind them.
// RUN: lamvil++ -fno-clang -std=c++17 %s -o %t && %t | FileCheck %s
extern "C" int printf(const char *, ...);
using Size = decltype(sizeof 0);
template <class T> struct Id { using type = T; template <class U> using Ignore = T; };
template <int N> struct Int { using type = int; };
template <class... T> struct List {};
template <class T> T make();
template <Size N, Size F> void show(const char *name) { printf("%s %d %d\n", name, int(N), int(F)); }

template <class... A, class F> void member(typename Id<A>::type..., F) { show<sizeof...(A), sizeof(F)>("member"); }
template <class... A, class F> void pointer(const typename Id<A>::type *..., F) {
  show<sizeof...(A), sizeof(F)>("pointer");
}
template <class... A, class F> void alias(typename Id<A>::template Ignore<int>..., F) {
  show<sizeof...(A), sizeof(F)>("alias");
}
template <class... A, class F> void expression(decltype(make<A>())..., F) {
  show<sizeof...(A), sizeof(F)>("expression");
}
template <int... N, class F> void value(typename Int<N>::type..., F) { show<sizeof...(N), sizeof(F)>("value"); }
template <int... N, class F> void bound(const char (&...)[sizeof...(N) + N], F) {
  show<sizeof...(N), sizeof(F)>("bound");
}
template <class... A, class F> void variadic(List<char, A>..., F) { show<sizeof...(A), sizeof(F)>("variadic"); }
template <class... A, class F> void earlier(List<A...>, typename Id<A>::type..., F) {
  show<sizeof...(A), sizeof(F)>("earlier");
}
template <class... A, class F> void plain(A..., F) { show<sizeof...(A), sizeof(F)>("plain"); }
template <class... A, class F> void inner(void (*)(typename Id<A>::type..., F)) {
  show<sizeof...(A), sizeof(F)>("inner");
}
void of_int_char(int, char) {}

// The same where a function type gives the arguments.
template void plain<int>(int, long);
template <> void plain<int>(int, short) { printf("specialization\n"); }

int main() {
  int i = 0;
  // CHECK: member 1 1
  member<double>(1, 'a');
  // CHECK-NEXT: member 2 8
  member<int, long>(1, 2, 3.5);
  // CHECK-NEXT: pointer 1 1
  pointer<int>(&i, 'a');
  // CHECK-NEXT: alias 1 1
  alias<double>(1, 'a');
  // CHECK-NEXT: expression 1 1
  expression<double>(1, 'a');
  // CHECK-NEXT: value 2 8
  value<1, 2>(1, 2, 3.5);
  // CHECK-NEXT: bound 2 1
  bound<1, 2>("ab", "abc", 'a');
  // CHECK-NEXT: variadic 1 8
  variadic<int>(List<char, int>(), 2.5);
  // CHECK-NEXT: earlier 2 1
  earlier(List<int, long>(), 1, 2, 'a');
  // CHECK-NEXT: inner 1 1
  inner<int>(of_int_char);
  // CHECK-NEXT: specialization
  plain<int>(1, short(2));
  void (*one)(int, char) = plain<int>, (*two)(int, long, double) = plain<int, long>, (*none)(char) = plain;
  // CHECK-NEXT: plain 1 1
  one(1, 'a');
  // CHECK-NEXT: plain 2 8
  two(1, 2, 3.5);
  // CHECK-NEXT: plain 0 1
  none('a');
}
