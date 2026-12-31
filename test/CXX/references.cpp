// -print-references: the declaration of each name, also in templates without an instance.
// RUN: lamvil++ -std=c++20 -fno-clang -fsyntax-only -print-references %s | sed 's/[^ ]*references.cpp://g' | FileCheck %s --match-full-lines
namespace ns {
struct Base {
  int m;
  static int s;
  void f(int);
  void f(double);
};
int Base::s = 1;
template <class T> concept Small = sizeof(T) < 8;
}
namespace ns {
template <class T, int N> struct Box : Base {
  T value;
  Box(T value) : value(value) {}
  T *data();
  int size() { return N + m; }
};
template <class U, int M> U *Box<U, M>::data() { return &value; }
}
using namespace ns;

// Nothing makes an instance: the overloads of a known class, the members of a template, and what only T knows.
template <Small T> int never(T t, Base &b, Box<T, 2> box) {
  b.f(1);
  b.f(2.0);
  t.unknown();
  auto [x, y] = box.data()->pair;
  return box.size() + box.m + y;
}
template <class T> struct Derived : Box<T, 1> {
  int get() { return this->size() + Box<T, 1>::m; }
};
template <class T> using Data = decltype(typename Box<T, 1>::Box(1).value);

struct Pair { int first, second; };
void one(int), one(char);
int main() {
  Pair p{.first = 1, .second = 2};
  int Base::*member = &Base::m;
  void (*pointer)(char) = one;
  auto add = [&, n = 3](int k) { return n + k + p.first; };
  return add(sizeof(Box<int, 3>));
}

// The function of an operator is at its token, unless it depends on T.
struct Number {
  Number operator+(Number) const;
  Number &operator++(), operator++(int);
  int operator[](int), operator()(int);
  Pair *operator->();
  explicit operator bool() const;
};
Number operator-(Number), operator""_n(unsigned long long);
template <class T> int operators(Number n, T t) {
  -n + n;
  ++n, n++;
  t + n;
  2_n + n;
  return n ? n[0] : n(1) + n->first;
}

// What is known of a parameter is its default argument.
template <class T, class Items = Box<T, 1>> int defaults(Items items) { return items.size() + items.m; }

// CHECK: 10:5: Base -> 4:8
// CHECK-NEXT: 10:11: s -> 6:14
// CHECK-NEXT: 11:43: T -> 11:17
// CHECK-NEXT: 13:11: ns -> 3:11
// CHECK-NEXT: 14:40: Base -> 4:8
// CHECK-NEXT: 15:3: T -> 14:17
// CHECK-NEXT: 16:3: Box -> 14:34
// CHECK-NEXT: 16:7: T -> 14:17
// CHECK-NEXT: 16:18: value -> 15:5
// CHECK-NEXT: 16:24: value -> 16:9
// CHECK-NEXT: 17:3: T -> 14:17
// CHECK-NEXT: 18:23: N -> 14:24
// CHECK-NEXT: 18:27: m -> 5:7
// CHECK-NEXT: 20:27: U -> 20:17
// CHECK-NEXT: 20:30: Box -> 14:34
// CHECK-NEXT: 20:34: U -> 20:17
// CHECK-NEXT: 20:37: M -> 20:24
// CHECK-NEXT: 20:41: data -> 17:6
// CHECK-NEXT: 20:58: value -> 15:5
// CHECK-NEXT: 22:17: ns -> 3:11
// CHECK-NEXT: 25:11: Small -> 11:28
// CHECK-NEXT: 25:30: T -> 25:17
// CHECK-NEXT: 25:35: Base -> 4:8
// CHECK-NEXT: 25:44: Box -> 14:34
// CHECK-NEXT: 25:48: T -> 25:17
// CHECK-NEXT: 26:3: b -> 25:41
// CHECK-NEXT: 26:5: f -> 7:8
// CHECK-NEXT: 27:3: b -> 25:41
// CHECK-NEXT: 27:5: f -> 8:8
// CHECK-NEXT: 28:3: t -> 25:32
// CHECK-NEXT: 29:17: box -> 25:54
// CHECK-NEXT: 29:21: data -> 17:6
// CHECK-NEXT: 30:10: box -> 25:54
// CHECK-NEXT: 30:14: size -> 18:7
// CHECK-NEXT: 30:23: box -> 25:54
// CHECK-NEXT: 30:27: m -> 5:7
// CHECK-NEXT: 30:31: y -> 29:12
// CHECK-NEXT: 32:37: Box -> 14:34
// CHECK-NEXT: 32:41: T -> 32:17
// CHECK-NEXT: 33:28: size -> 18:7
// CHECK-NEXT: 33:37: Box -> 14:34
// CHECK-NEXT: 33:41: T -> 32:17
// CHECK-NEXT: 33:48: m -> 5:7
// CHECK-NEXT: 35:51: Box -> 14:34
// CHECK-NEXT: 35:55: T -> 35:17
// CHECK-NEXT: 35:62: Box -> 14:34
// CHECK-NEXT: 35:69: value -> 15:5
// CHECK-NEXT: 40:3: Pair -> 37:8
// CHECK-NEXT: 40:11: first -> 37:19
// CHECK-NEXT: 40:23: second -> 37:26
// CHECK-NEXT: 41:7: Base -> 4:8
// CHECK-NEXT: 41:24: Base -> 4:8
// CHECK-NEXT: 41:30: m -> 5:7
// CHECK-NEXT: 42:27: one -> 38:16
// CHECK-NEXT: 43:41: n -> 43:18
// CHECK-NEXT: 43:45: k -> 43:29
// CHECK-NEXT: 43:49: p -> 40:8
// CHECK-NEXT: 43:51: first -> 37:19
// CHECK-NEXT: 44:10: add -> 43:8
// CHECK-NEXT: 44:13: operator() -> 43:24
// CHECK-NEXT: 44:21: Box -> 14:34
// CHECK-NEXT: 49:3: Number -> 48:8
// CHECK-NEXT: 49:20: Number -> 48:8
// CHECK-NEXT: 50:3: Number -> 48:8
// CHECK-NEXT: 52:3: Pair -> 37:8
// CHECK-NEXT: 55:1: Number -> 48:8
// CHECK-NEXT: 55:18: Number -> 48:8
// CHECK-NEXT: 56:34: Number -> 48:8
// CHECK-NEXT: 56:44: T -> 56:17
// CHECK-NEXT: 57:3: operator- -> 55:8
// CHECK-NEXT: 57:4: n -> 56:41
// CHECK-NEXT: 57:6: operator+ -> 49:10
// CHECK-NEXT: 57:8: n -> 56:41
// CHECK-NEXT: 58:3: operator++ -> 50:11
// CHECK-NEXT: 58:5: n -> 56:41
// CHECK-NEXT: 58:8: n -> 56:41
// CHECK-NEXT: 58:9: operator++ -> 50:25
// CHECK-NEXT: 59:3: t -> 56:46
// CHECK-NEXT: 59:7: n -> 56:41
// CHECK-NEXT: 60:3: operator""_n -> 55:27
// CHECK-NEXT: 60:7: operator+ -> 49:10
// CHECK-NEXT: 60:9: n -> 56:41
// CHECK-NEXT: 61:10: n -> 56:41
// CHECK-NEXT: 61:14: n -> 56:41
// CHECK-NEXT: 61:15: operator[] -> 51:7
// CHECK-NEXT: 61:21: n -> 56:41
// CHECK-NEXT: 61:22: operator() -> 51:24
// CHECK-NEXT: 61:28: n -> 56:41
// CHECK-NEXT: 61:29: operator-> -> 52:9
// CHECK-NEXT: 61:31: first -> 37:19
// CHECK-NEXT: 65:34: Box -> 14:34
// CHECK-NEXT: 65:38: T -> 65:17
// CHECK-NEXT: 65:58: Items -> 65:26
// CHECK-NEXT: 65:80: items -> 65:64
// CHECK-NEXT: 65:86: size -> 18:7
// CHECK-NEXT: 65:95: items -> 65:64
// CHECK-NEXT: 65:101: m -> 5:7
// CHECK-NOT: {{.}}
