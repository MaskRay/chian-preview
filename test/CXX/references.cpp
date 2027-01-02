// -print-references: the declaration of each name, also in templates without an instance.
// RUN: lamvil++ -std=c++20 -fno-clang -fsyntax-only -print-references %s | grep -v -e ' from ' -e ': file$' | sed 's/[^ ]*references.cpp://g' | FileCheck %s --match-full-lines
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

// What a name does where it stands, also through parentheses; not what the expression around it points to.
template <class T> void roles(Number *n, int i, T t) {
  Pair s, *q = &s;
  (s.first) = i;
  q->second += 1, ++i, i--;
  int *a = &s.second;
  *a = t.value = 0;
}

// A base by its own name, not by an alias or a parameter.
using Same = Pair;
template <class T> struct Bases : Same, T {};
template <class T> struct Traits { using type = T; };
template <class T> struct Dependent : Traits<T>::type {};

// What only the analysis of an expression finds: a read, and a call that dispatches on the dynamic type.
struct Shape {
  virtual int area();
  int width, &depth;
};
int reads(Shape &s, Shape v, int *p, int &r) {
  v.area();
  r = s.width + *p + r + s.depth;
  return s.area() + s.Shape::area();
}

// A lambda is in the function around it. That of a variable or a field is in none, or in the class.
int global = [](int q) { return q; }(1);
struct Holds { int field = [](int q) { return [q] { return q; }(); }(global); };

// Constructors and conversion functions are called without their names. What a constructor calls for a base that it
// does not mention has no place.
struct Made {
  Made();
  Made(int);
  operator bool() const;
};
struct From : Made {
  Made member;
  From() : member(1) {}
};
void take(Made);
Made make(int *v) {
  Made a, b(2), *p = new Made(3);
  take(v[0]);
  if (a)
    [] { Made c = 4; };
  return v[1];
}
// What default arguments and member initializers call where they are used is where they are written.
struct Held {
  Made m = 5;
};
void by(const Made & = 6);
void use() {
  Held h;
  by();
}

// An implicit member is where its class is defined, and a builtin template is nowhere.
class Forward;
void assign(Forward &a, Forward &b);
class Forward {};
void assign(Forward &a, Forward &b) { a = b; __type_pack_element<0, int> element; }

// A friend means the declaration that it matches, not the first of the name, and is of its scope.
struct Over { void m(int); void m(char *); void m(Over *, int); };
void overloaded(int); void overloaded(char *);
void later(Over &);
namespace space { class Made; template <class E> Made make(E); template <class E> Made make(E *); }
namespace space { class Made { template <class E> friend Made space::make(E *); }; }
class Friends {
  friend void Over::m(int);
  friend void Over::m(char *);
  friend void ::overloaded(char *);
  friend void overloaded(int);
  friend void later(Over &o) { o.m(1); }
};

// The value of a parameter has no place in an instance: the uses in the template stay.
template <bool Add, int N> int valued(int b) { int a[N]; if (Add) b += N; return b; }
int makes_valued = valued<true, 1>(0);

// An implicit conversion is at what it converts, not at what is declared.
Made converts(Made *p) {
  Made c = 4, d = {5}, e{6};
  const Made &r = 7;
  int i = c;
  return {};
}

// What no instance says is guessed by the number of arguments and the constness of the object.
template <class T> struct Sized { int size() const; };
template <class T> struct Picked : Sized<T> {
  using B = Sized<T>;
  using B::size;
  void get(int);
  void get(int, int = 0, ...);
  void get();
  T &back();
  const T &back() const;
};
template <class T> void picks(Picked<T> &p, const Picked<T> &c, const Picked<T> *q) {
  p.get(), p.get(1), p.get(1, 2), p.back(), c.back(), q->back(), p.size();
}

// The operator* of a range-for is at the ':'.
struct Walker {
  int &operator*() const;
  Walker &operator++();
  bool operator!=(const Walker &) const;
};
struct Walked { Walker begin(), end(); };
void walks(Walked w) {
  for (int x : w)
    ;
}

// A class that a friend declaration names first is declared where it is next.
struct Friendly {
  friend class Later;
  template <class T> friend struct Deferred;
};
class Later;
template <class T> struct Deferred;
Later *later(Deferred<int> *);

// A template-id names the explicit or partial specialization that it is an instance of, unless it is dependent.
template <class T> struct Picks { int y; };
template <> struct Picks<bool> { int z; };
template <class T> struct Picks<T *> { int w; };
void specialized(Picks<bool> a, Picks<int *> b, Picks<int> c) {}
template <class T> void open(Picks<T *> p, Picks<bool> q) {}

// A(S(n)) calls two constructors at one place, and a range-for converts each element at the ':'.
struct Inner { Inner(int); };
struct Outer { Outer(Inner); };
void nests(Walked w) {
  Outer o = Inner(1);
  for (Inner i : w)
    ;
}

// In a const member function, a member and *this are const.
template <class T> struct Cell { int pick(); int pick() const; };
template <class T> struct Cells {
  Cell<T> cell;
  int picked();
  int picked() const;
  int lasts() const { return cell.pick() + picked(); }
  int firsts() { return cell.pick() + picked(); }
};

// The operator() of (*d)() is at its parenthesis, the operator* at the '*'.
struct Runs { void operator()(int); };
struct Points { Runs &operator*() const; };
void runs(Points d) { (*d)(1); }

// The parameter of the constructor does not hide a member of an anonymous union in its initializer.
struct Either { Either(int data) : data(data) {} union { int data; long other; }; };

// A call of a forwarding function, as make_unique, is also one of the constructors that it reaches with new.
struct Item { Item(int); Item(int, int); };
template <class T, class... Args> T *make(Args &&...args) { return new T(static_cast<Args &&>(args)...); }
struct Keeps { template <class... Args> Keeps(Args &&...args) { make<Item>(static_cast<Args &&>(args)...); } };
template <class... Args> void emplace(Args... args) { Keeps k(args...); }
void builds() { make<Item>(1), emplace(2, 3); }

// The elements of a range that depends on no parameter have their type also in a template, and so do bindings.
struct Seq { int operator[](int) const; };
struct Both { int n; Seq seq; };
template <class T> void elements(Both (&all)[2], Both one) {
  for (auto &b : all) b.seq[0];
  for (auto &[n, q] : all) q[n];
  for (Seq &q : T::all) q[0];
  auto [n, q] = one;
  q[n];
}

template <class T> struct Linked { int value; Linked *next; };
template <class T> int pointers(T t, Linked<T> *list) {
  auto *made = new Linked<T>(t);
  auto address = &list[t];
  return made->value + address->next->value;
}


// CHECK: 10:5: Base -> 4:8
// CHECK-NEXT: 10:11: s -> 6:14
// CHECK-NEXT: 11:43: T -> 11:17
// CHECK-NEXT: 13:11: ns -> 3:11
// CHECK-NEXT: 14:40: Base -> 4:8 [base] in 14:34
// CHECK-NEXT: 15:3: T -> 14:17 in 14:34
// CHECK-NEXT: 16:3: Box -> 14:34 in 14:34
// CHECK-NEXT: 16:7: T -> 14:17 in 16:3
// CHECK-NEXT: 16:18: value -> 15:5 [write] in 16:3
// CHECK-NEXT: 16:24: value -> 16:9 in 16:3
// CHECK-NEXT: 17:3: T -> 14:17 in 17:6
// CHECK-NEXT: 18:23: N -> 14:24 in 18:7
// CHECK-NEXT: 18:27: m -> 5:7 in 18:7
// CHECK-NEXT: 20:27: U -> 20:17 in 17:6
// CHECK-NEXT: 20:30: Box -> 14:34
// CHECK-NEXT: 20:34: U -> 20:17
// CHECK-NEXT: 20:37: M -> 20:24
// CHECK-NEXT: 20:41: data -> 17:6
// CHECK-NEXT: 20:58: value -> 15:5 [address] in 17:6
// CHECK-NEXT: 22:17: ns -> 3:11
// CHECK-NEXT: 25:11: Small -> 11:28 in 25:24
// CHECK-NEXT: 25:30: T -> 25:17 in 25:24
// CHECK-NEXT: 25:35: Base -> 4:8 in 25:24
// CHECK-NEXT: 25:44: Box -> 14:34 in 25:24
// CHECK-NEXT: 25:48: T -> 25:17 in 25:24
// CHECK-NEXT: 26:3: b -> 25:41 in 25:24
// CHECK-NEXT: 26:5: f -> 7:8 [call] in 25:24
// CHECK-NEXT: 27:3: b -> 25:41 in 25:24
// CHECK-NEXT: 27:5: f -> 8:8 [call] in 25:24
// CHECK-NEXT: 28:3: t -> 25:32 in 25:24
// CHECK-NEXT: 29:17: box -> 25:54 in 25:24
// CHECK-NEXT: 29:21: data -> 17:6 [call] in 25:24
// CHECK-NEXT: 30:10: box -> 25:54 in 25:24
// CHECK-NEXT: 30:14: size -> 18:7 [call] in 25:24
// CHECK-NEXT: 30:23: box -> 25:54 in 25:24
// CHECK-NEXT: 30:27: m -> 5:7 in 25:24
// CHECK-NEXT: 30:31: y -> 29:12 in 25:24
// CHECK-NEXT: 32:37: Box -> 14:34 [base] in 32:27
// CHECK-NEXT: 32:41: T -> 32:17 in 32:27
// CHECK-NEXT: 33:28: size -> 18:7 [call] in 33:7
// CHECK-NEXT: 33:37: Box -> 14:34 in 33:7
// CHECK-NEXT: 33:41: T -> 32:17 in 33:7
// CHECK-NEXT: 33:48: m -> 5:7 in 33:7
// CHECK-NEXT: 35:51: Box -> 14:34
// CHECK-NEXT: 35:55: T -> 35:17
// CHECK-NEXT: 35:62: Box -> 14:34
// CHECK-NEXT: 35:69: value -> 15:5
// CHECK-NEXT: 40:3: Pair -> 37:8 in 39:5
// CHECK-NEXT: 40:11: first -> 37:19 in 39:5
// CHECK-NEXT: 40:23: second -> 37:26 in 39:5
// CHECK-NEXT: 41:7: Base -> 4:8 in 39:5
// CHECK-NEXT: 41:24: Base -> 4:8 in 39:5
// CHECK-NEXT: 41:30: m -> 5:7 [address] in 39:5
// CHECK-NEXT: 42:27: one -> 38:16 in 39:5
// CHECK-NEXT: 43:41: n -> 43:18 [read] in 39:5
// CHECK-NEXT: 43:45: k -> 43:29 [read] in 39:5
// CHECK-NEXT: 43:49: p -> 40:8 in 39:5
// CHECK-NEXT: 43:51: first -> 37:19 [read] in 39:5
// CHECK-NEXT: 44:10: add -> 43:8 in 39:5
// CHECK-NEXT: 44:13: operator() -> 43:24 [call] in 39:5
// CHECK-NEXT: 44:21: Box -> 14:34 in 39:5
// CHECK-NEXT: 49:3: Number -> 48:8 in 49:10
// CHECK-NEXT: 49:20: Number -> 48:8 in 49:10
// CHECK-NEXT: 50:3: Number -> 48:8 in 50:11
// CHECK-NEXT: 52:3: Pair -> 37:8 in 52:9
// CHECK-NEXT: 55:1: Number -> 48:8 in 55:8
// CHECK-NEXT: 55:18: Number -> 48:8 in 55:8
// CHECK-NEXT: 56:34: Number -> 48:8 in 56:24
// CHECK-NEXT: 56:44: T -> 56:17 in 56:24
// CHECK-NEXT: 57:3: operator- -> 55:8 [call] in 56:24
// CHECK-NEXT: 57:4: n -> 56:41 in 56:24
// CHECK-NEXT: 57:6: operator+ -> 49:10 [call] in 56:24
// CHECK-NEXT: 57:8: n -> 56:41 in 56:24
// CHECK-NEXT: 58:3: operator++ -> 50:11 [call] in 56:24
// CHECK-NEXT: 58:5: n -> 56:41 [read write] in 56:24
// CHECK-NEXT: 58:8: n -> 56:41 [read write] in 56:24
// CHECK-NEXT: 58:9: operator++ -> 50:25 [call] in 56:24
// CHECK-NEXT: 59:3: t -> 56:46 in 56:24
// CHECK-NEXT: 59:7: n -> 56:41 in 56:24
// CHECK-NEXT: 60:3: operator""_n -> 55:27 [call] in 56:24
// CHECK-NEXT: 60:7: operator+ -> 49:10 [call] in 56:24
// CHECK-NEXT: 60:9: n -> 56:41 in 56:24
// CHECK-NEXT: 61:10: operator bool -> 53:12 [call implicit] in 56:24
// CHECK-NEXT: 61:10: n -> 56:41 in 56:24
// CHECK-NEXT: 61:14: n -> 56:41 in 56:24
// CHECK-NEXT: 61:15: operator[] -> 51:7 [call] in 56:24
// CHECK-NEXT: 61:21: n -> 56:41 in 56:24
// CHECK-NEXT: 61:22: operator() -> 51:24 [call] in 56:24
// CHECK-NEXT: 61:28: n -> 56:41 in 56:24
// CHECK-NEXT: 61:29: operator-> -> 52:9 [call] in 56:24
// CHECK-NEXT: 61:31: first -> 37:19 [read] in 56:24
// CHECK-NEXT: 65:34: Box -> 14:34 in 65:49
// CHECK-NEXT: 65:38: T -> 65:17 in 65:49
// CHECK-NEXT: 65:58: Items -> 65:26 in 65:49
// CHECK-NEXT: 65:80: items -> 65:64 in 65:49
// CHECK-NEXT: 65:86: size -> 18:7 [call] in 65:49
// CHECK-NEXT: 65:95: items -> 65:64 in 65:49
// CHECK-NEXT: 65:101: m -> 5:7 in 65:49
// CHECK-NEXT: 68:31: Number -> 48:8 in 68:25
// CHECK-NEXT: 68:49: T -> 68:17 in 68:25
// CHECK-NEXT: 69:3: Pair -> 37:8 in 68:25
// CHECK-NEXT: 69:17: s -> 69:8 [address] in 68:25
// CHECK-NEXT: 70:4: s -> 69:8 in 68:25
// CHECK-NEXT: 70:6: first -> 37:19 [write] in 68:25
// CHECK-NEXT: 70:15: i -> 68:46 [read] in 68:25
// CHECK-NEXT: 71:3: q -> 69:12 [read] in 68:25
// CHECK-NEXT: 71:6: second -> 37:26 [read write] in 68:25
// CHECK-NEXT: 71:21: i -> 68:46 [read write] in 68:25
// CHECK-NEXT: 71:24: i -> 68:46 [read write] in 68:25
// CHECK-NEXT: 72:13: s -> 69:8 in 68:25
// CHECK-NEXT: 72:15: second -> 37:26 [address] in 68:25
// CHECK-NEXT: 73:4: a -> 72:8 [read] in 68:25
// CHECK-NEXT: 73:8: t -> 68:51 in 68:25
// CHECK-NEXT: 77:14: Pair -> 37:8
// CHECK-NEXT: 78:35: Same -> 77:7 in 78:27
// CHECK-NEXT: 78:41: T -> 78:17 in 78:27
// CHECK-NEXT: 79:49: T -> 79:17 in 79:27
// CHECK-NEXT: 80:39: Traits -> 79:27 in 80:27
// CHECK-NEXT: 80:46: T -> 80:17 in 80:27
// CHECK-NEXT: 80:50: type -> 79:42 [base] in 80:27
// CHECK-NEXT: 87:11: Shape -> 83:8 in 87:5
// CHECK-NEXT: 87:21: Shape -> 83:8 in 87:5
// CHECK-NEXT: 88:3: v -> 87:27 in 87:5
// CHECK-NEXT: 88:5: area -> 84:15 [call dynamic] in 87:5
// CHECK-NEXT: 89:3: r -> 87:43 [write] in 87:5
// CHECK-NEXT: 89:7: s -> 87:18 in 87:5
// CHECK-NEXT: 89:9: width -> 85:7 [read] in 87:5
// CHECK-NEXT: 89:18: p -> 87:35 [read] in 87:5
// CHECK-NEXT: 89:22: r -> 87:43 [read] in 87:5
// CHECK-NEXT: 89:26: s -> 87:18 in 87:5
// CHECK-NEXT: 89:28: depth -> 85:15 [read] in 87:5
// CHECK-NEXT: 90:10: s -> 87:18 in 87:5
// CHECK-NEXT: 90:12: area -> 84:15 [call dynamic] in 87:5
// CHECK-NEXT: 90:21: s -> 87:18 in 87:5
// CHECK-NEXT: 90:23: Shape -> 83:8 in 87:5
// CHECK-NEXT: 90:30: area -> 84:15 [call] in 87:5
// CHECK-NEXT: 94:33: q -> 94:21 [read]
// CHECK-NEXT: 94:37: operator() -> 94:16 [call]
// CHECK-NEXT: 95:48: q -> 95:35 in 95:8
// CHECK-NEXT: 95:60: q -> 95:35 [read] in 95:8
// CHECK-NEXT: 95:64: operator() -> 95:51 [call] in 95:8
// CHECK-NEXT: 95:69: operator() -> 95:30 [call] in 95:8
// CHECK-NEXT: 95:70: global -> 94:5 [read] in 95:8
// CHECK-NEXT: 100:3: Made -> 99:8 in 99:8
// CHECK-NEXT: 101:3: Made -> 99:8 in 99:8
// CHECK-NEXT: 104:15: Made -> 99:8 [base] in 104:8
// CHECK-NEXT: 105:3: Made -> 99:8 in 104:8
// CHECK-NEXT: 106:3: From -> 104:8 in 104:8
// CHECK-NEXT: 106:12: Made -> 101:3 [call implicit] in 106:3
// CHECK-NEXT: 106:12: member -> 105:8 [write] in 106:3
// CHECK-NEXT: 108:11: Made -> 99:8 in 108:6
// CHECK-NEXT: 109:1: Made -> 99:8 in 109:6
// CHECK-NEXT: 110:3: Made -> 99:8 in 109:6
// CHECK-NEXT: 110:8: Made -> 100:3 [call implicit] in 109:6
// CHECK-NEXT: 110:11: Made -> 101:3 [call implicit] in 109:6
// CHECK-NEXT: 110:26: Made -> 99:8 in 109:6
// CHECK-NEXT: 110:26: Made -> 101:3 [call implicit] in 109:6
// CHECK-NEXT: 111:3: take -> 108:6 [call] in 109:6
// CHECK-NEXT: 111:8: Made -> 101:3 [call implicit] in 109:6
// CHECK-NEXT: 111:8: v -> 109:16 [read] in 109:6
// CHECK-NEXT: 112:7: operator bool -> 102:3 [call implicit] in 109:6
// CHECK-NEXT: 112:7: a -> 110:8 in 109:6
// CHECK-NEXT: 113:10: Made -> 99:8 in 109:6
// CHECK-NEXT: 113:19: Made -> 101:3 [call implicit] in 109:6
// CHECK-NEXT: 114:10: Made -> 101:3 [call implicit] in 109:6
// CHECK-NEXT: 114:10: v -> 109:16 [read] in 109:6
// CHECK-NEXT: 118:3: Made -> 99:8 in 117:8
// CHECK-NEXT: 118:12: Made -> 101:3 [call implicit] in 117:8
// CHECK-NEXT: 120:15: Made -> 99:8 in 120:6
// CHECK-NEXT: 120:24: Made -> 101:3 [call implicit] in 120:6
// CHECK-NEXT: 122:3: Held -> 117:8 in 121:6
// CHECK-NEXT: 123:3: by -> 120:6 [call] in 121:6
// CHECK-NEXT: 127:7: Forward -> 129:7
// CHECK-NEXT: 128:13: Forward -> 129:7 in 128:6
// CHECK-NEXT: 128:25: Forward -> 129:7 in 128:6
// CHECK-NEXT: 130:6: assign -> 128:6
// CHECK-NEXT: 130:13: Forward -> 129:7 in 128:6
// CHECK-NEXT: 130:25: Forward -> 129:7 in 128:6
// CHECK-NEXT: 130:39: a -> 130:22 [write] in 128:6
// CHECK-NEXT: 130:41: operator= -> 129:7 [call] in 128:6
// CHECK-NEXT: 130:43: b -> 130:34 in 128:6
// CHECK-NEXT: 133:51: Over -> 133:8 in 133:49
// CHECK-NEXT: 135:12: Over -> 133:8 in 135:6
// CHECK-NEXT: 136:25: Made -> 137:25
// CHECK-NEXT: 136:50: Made -> 137:25 in 136:55
// CHECK-NEXT: 136:60: E -> 136:47 in 136:55
// CHECK-NEXT: 136:83: Made -> 137:25 in 136:88
// CHECK-NEXT: 136:93: E -> 136:80 in 136:88
// CHECK-NEXT: 137:11: space -> 136:11
// CHECK-NEXT: 137:58: Made -> 137:25 in 137:25
// CHECK-NEXT: 137:63: space -> 136:11 in 137:25
// CHECK-NEXT: 137:70: make -> 136:88 in 137:25
// CHECK-NEXT: 137:75: E -> 137:48 in 137:25
// CHECK-NEXT: 139:15: Over -> 133:8 in 138:7
// CHECK-NEXT: 139:21: m -> 133:20 in 138:7
// CHECK-NEXT: 140:15: Over -> 133:8 in 138:7
// CHECK-NEXT: 140:21: m -> 133:33 in 138:7
// CHECK-NEXT: 141:17: overloaded -> 134:28 in 138:7
// CHECK-NEXT: 142:15: overloaded -> 134:6 in 138:7
// CHECK-NEXT: 143:15: later -> 135:6 in 138:7
// CHECK-NEXT: 143:21: Over -> 133:8 in 135:6
// CHECK-NEXT: 143:32: o -> 143:27 in 135:6
// CHECK-NEXT: 143:34: m -> 133:20 [call] in 135:6
// CHECK-NEXT: 147:54: N -> 147:25 in 147:32
// CHECK-NEXT: 147:62: Add -> 147:16 in 147:32
// CHECK-NEXT: 147:67: b -> 147:43 [read write] in 147:32
// CHECK-NEXT: 147:72: N -> 147:25 in 147:32
// CHECK-NEXT: 147:82: b -> 147:43 [read] in 147:32
// CHECK-NEXT: 148:20: valued -> 147:32 [call]
// CHECK-NEXT: 151:1: Made -> 99:8 in 151:6
// CHECK-NEXT: 151:15: Made -> 99:8 in 151:6
// CHECK-NEXT: 152:3: Made -> 99:8 in 151:6
// CHECK-NEXT: 152:12: Made -> 101:3 [call implicit] in 151:6
// CHECK-NEXT: 152:19: Made -> 101:3 [call implicit] in 151:6
// CHECK-NEXT: 152:24: Made -> 101:3 [call implicit] in 151:6
// CHECK-NEXT: 153:9: Made -> 99:8 in 151:6
// CHECK-NEXT: 153:19: Made -> 101:3 [call implicit] in 151:6
// CHECK-NEXT: 154:11: operator bool -> 102:3 [call implicit] in 151:6
// CHECK-NEXT: 154:11: c -> 152:8 in 151:6
// CHECK-NEXT: 155:10: Made -> 100:3 [call implicit] in 151:6
// CHECK-NEXT: 160:36: Sized -> 159:27 [base] in 160:27
// CHECK-NEXT: 160:42: T -> 160:17 in 160:27
// CHECK-NEXT: 161:13: Sized -> 159:27 in 160:27
// CHECK-NEXT: 161:19: T -> 160:17 in 160:27
// CHECK-NEXT: 162:9: B -> 161:9 in 160:27
// CHECK-NEXT: 162:12: size -> 159:39 in 160:27
// CHECK-NEXT: 166:3: T -> 160:17 in 166:6
// CHECK-NEXT: 167:9: T -> 160:17 in 167:12
// CHECK-NEXT: 169:31: Picked -> 160:27 in 169:25
// CHECK-NEXT: 169:38: T -> 169:17 in 169:25
// CHECK-NEXT: 169:51: Picked -> 160:27 in 169:25
// CHECK-NEXT: 169:58: T -> 169:17 in 169:25
// CHECK-NEXT: 169:71: Picked -> 160:27 in 169:25
// CHECK-NEXT: 169:78: T -> 169:17 in 169:25
// CHECK-NEXT: 170:3: p -> 169:42 in 169:25
// CHECK-NEXT: 170:5: get -> 165:8 [call] in 169:25
// CHECK-NEXT: 170:12: p -> 169:42 in 169:25
// CHECK-NEXT: 170:14: get -> 163:8 [call] in 169:25
// CHECK-NEXT: 170:22: p -> 169:42 in 169:25
// CHECK-NEXT: 170:24: get -> 164:8 [call] in 169:25
// CHECK-NEXT: 170:35: p -> 169:42 in 169:25
// CHECK-NEXT: 170:37: back -> 166:6 [call] in 169:25
// CHECK-NEXT: 170:45: c -> 169:62 in 169:25
// CHECK-NEXT: 170:47: back -> 167:12 [call] in 169:25
// CHECK-NEXT: 170:55: q -> 169:82 in 169:25
// CHECK-NEXT: 170:58: back -> 167:12 [call] in 169:25
// CHECK-NEXT: 170:66: p -> 169:42 in 169:25
// CHECK-NEXT: 170:68: size -> 159:39 [call] in 169:25
// CHECK-NEXT: 176:3: Walker -> 174:8 in 176:11
// CHECK-NEXT: 177:25: Walker -> 174:8 in 177:8
// CHECK-NEXT: 179:17: Walker -> 174:8 in 179:24
// CHECK-NEXT: 180:12: Walked -> 179:8 in 180:6
// CHECK-NEXT: 181:14: operator* -> 175:8 [call implicit] in 180:6
// CHECK-NEXT: 181:16: w -> 180:19 in 180:6
// CHECK-NEXT: 187:16: Later -> 190:7 in 186:8
// CHECK-NEXT: 188:36: Deferred -> 191:27 in 186:8
// CHECK-NEXT: 192:1: Later -> 190:7 in 192:8
// CHECK-NEXT: 192:14: Deferred -> 191:27 in 192:8
// CHECK-NEXT: 196:20: Picks -> 195:27
// CHECK-NEXT: 197:27: Picks -> 195:27
// CHECK-NEXT: 197:33: T -> 197:17 in 197:27
// CHECK-NEXT: 198:18: Picks -> 196:20 in 198:6
// CHECK-NEXT: 198:33: Picks -> 197:27 in 198:6
// CHECK-NEXT: 198:49: Picks -> 195:27 in 198:6
// CHECK-NEXT: 199:30: Picks -> 195:27 in 199:25
// CHECK-NEXT: 199:36: T -> 199:17 in 199:25
// CHECK-NEXT: 199:44: Picks -> 196:20 in 199:25
// CHECK-NEXT: 202:16: Inner -> 202:8 in 202:8
// CHECK-NEXT: 203:16: Outer -> 203:8 in 203:8
// CHECK-NEXT: 203:22: Inner -> 202:8 in 203:16
// CHECK-NEXT: 204:12: Walked -> 179:8 in 204:6
// CHECK-NEXT: 205:3: Outer -> 203:8 in 204:6
// CHECK-NEXT: 205:13: Inner -> 202:8 in 204:6
// CHECK-NEXT: 205:13: Inner -> 202:16 [call implicit] in 204:6
// CHECK-NEXT: 205:13: Outer -> 203:16 [call implicit] in 204:6
// CHECK-NEXT: 206:8: Inner -> 202:8 in 204:6
// CHECK-NEXT: 206:16: operator* -> 175:8 [call implicit] in 204:6
// CHECK-NEXT: 206:16: Inner -> 202:16 [call implicit] in 204:6
// CHECK-NEXT: 206:18: w -> 204:19 in 204:6
// CHECK-NEXT: 213:3: Cell -> 211:27 in 212:27
// CHECK-NEXT: 213:8: T -> 212:17 in 212:27
// CHECK-NEXT: 216:30: cell -> 213:11 in 216:7
// CHECK-NEXT: 216:35: pick -> 211:50 [call] in 216:7
// CHECK-NEXT: 216:44: picked -> 215:7 [call] in 216:7
// CHECK-NEXT: 217:25: cell -> 213:11 in 217:7
// CHECK-NEXT: 217:30: pick -> 211:38 [call] in 217:7
// CHECK-NEXT: 217:39: picked -> 214:7 [call] in 217:7
// CHECK-NEXT: 222:17: Runs -> 221:8 in 222:23
// CHECK-NEXT: 223:11: Points -> 222:8 in 223:6
// CHECK-NEXT: 223:24: operator* -> 222:23 [call] in 223:6
// CHECK-NEXT: 223:25: d -> 223:18 in 223:6
// CHECK-NEXT: 223:27: operator() -> 221:20 [call] in 223:6
// CHECK-NEXT: 226:17: Either -> 226:8 in 226:8
// CHECK-NEXT: 226:36: data -> 226:62 [write] in 226:17
// CHECK-NEXT: 226:41: data -> 226:28 [read] in 226:17
// CHECK-NEXT: 229:15: Item -> 229:8 in 229:8
// CHECK-NEXT: 229:26: Item -> 229:8 in 229:8
// CHECK-NEXT: 230:35: T -> 230:17 in 230:38
// CHECK-NEXT: 230:43: Args -> 230:29 in 230:38
// CHECK-NEXT: 230:72: Item -> 229:26 [call implicit] in 230:38
// CHECK-NEXT: 230:72: T -> 230:17 in 230:38
// CHECK-NEXT: 230:86: Args -> 230:29 in 230:38
// CHECK-NEXT: 230:95: args -> 230:53 [read] in 230:38
// CHECK-NEXT: 231:41: Keeps -> 231:8 in 231:41
// CHECK-NEXT: 231:47: Args -> 231:35 in 231:41
// CHECK-NEXT: 231:65: make -> 230:38 [call] in 231:41
// CHECK-NEXT: 231:70: Item -> 229:8 in 231:41
// CHECK-NEXT: 231:88: Args -> 231:35 in 231:41
// CHECK-NEXT: 231:97: args -> 231:57 in 231:41
// CHECK-NEXT: 232:39: Args -> 232:20 in 232:31
// CHECK-NEXT: 232:55: Keeps -> 231:8 in 232:31
// CHECK-NEXT: 232:61: Keeps -> 231:41 [call implicit] in 232:31
// CHECK-NEXT: 232:63: args -> 232:47 in 232:31
// CHECK-NEXT: 233:17: Item -> 229:15 [call implicit] in 233:6
// CHECK-NEXT: 233:17: make -> 230:38 [call] in 233:6
// CHECK-NEXT: 233:22: Item -> 229:8 in 233:6
// CHECK-NEXT: 233:32: Item -> 229:26 [call implicit] in 233:6
// CHECK-NEXT: 233:32: emplace -> 232:31 [call] in 233:6
// CHECK-NEXT: 237:22: Seq -> 236:8 in 237:8
// CHECK-NEXT: 238:34: Both -> 237:8 in 238:25
// CHECK-NEXT: 238:50: Both -> 237:8 in 238:25
// CHECK-NEXT: 239:18: all -> 238:41 in 238:25
// CHECK-NEXT: 239:23: b -> 239:14 in 238:25
// CHECK-NEXT: 239:25: seq -> 237:26 in 238:25
// CHECK-NEXT: 239:28: operator[] -> 236:18 [call] in 238:25
// CHECK-NEXT: 240:23: all -> 238:41 in 238:25
// CHECK-NEXT: 240:28: q -> 240:18 in 238:25
// CHECK-NEXT: 240:29: operator[] -> 236:18 [call] in 238:25
// CHECK-NEXT: 240:30: n -> 240:15 [read] in 238:25
// CHECK-NEXT: 241:8: Seq -> 236:8 in 238:25
// CHECK-NEXT: 241:17: T -> 238:17 in 238:25
// CHECK-NEXT: 241:25: q -> 241:13 in 238:25
// CHECK-NEXT: 241:26: operator[] -> 236:18 [call] in 238:25
// CHECK-NEXT: 242:17: one -> 238:55 in 238:25
// CHECK-NEXT: 243:3: q -> 242:12 in 238:25
// CHECK-NEXT: 243:4: operator[] -> 236:18 [call] in 238:25
// CHECK-NEXT: 243:5: n -> 242:9 [read] in 238:25
// CHECK-NEXT: 246:47: Linked -> 246:27 in 246:27
// CHECK-NEXT: 247:33: T -> 247:17 in 247:24
// CHECK-NEXT: 247:38: Linked -> 246:27 in 247:24
// CHECK-NEXT: 247:45: T -> 247:17 in 247:24
// CHECK-NEXT: 248:20: Linked -> 246:27 in 247:24
// CHECK-NEXT: 248:27: T -> 247:17 in 247:24
// CHECK-NEXT: 248:30: t -> 247:35 in 247:24
// CHECK-NEXT: 249:19: list -> 247:49 in 247:24
// CHECK-NEXT: 249:24: t -> 247:35 in 247:24
// CHECK-NEXT: 250:10: made -> 248:9 in 247:24
// CHECK-NEXT: 250:16: value -> 246:40 in 247:24
// CHECK-NEXT: 250:24: address -> 249:8 in 247:24
// CHECK-NEXT: 250:33: next -> 246:55 in 247:24
// CHECK-NEXT: 250:39: value -> 246:40 in 247:24
// CHECK-NOT: {{.}}

// A class without a name has none for its destructor to refer to. The second error makes the exit status certain.
// RUN: echo 'struct { ~A(); } x; int y = nope;' > %t.cpp
// RUN: not lamvil++ -fno-clang -fsyntax-only -print-references %t.cpp >/dev/null 2>&1
