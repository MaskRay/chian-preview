// -print-references also prints each declaration: its kind, extent and parent, the class, enumeration or alias
// that its type names, and what virtual functions override.
// RUN: lamvil++ -std=c++20 -fno-clang -fsyntax-only -print-references %s | sed 's/[^ ]*declarations.cpp://g; s/ id [0-9a-f]*$//' | grep -E ' from |\[override\]' | FileCheck %s --match-full-lines

namespace A::B {
inline namespace v {
namespace {
int in_unnamed, second;
}
} // namespace v
} // namespace A::B
namespace C = A::B;

struct S;
struct S {
  struct {
    int in_struct;
  } member;
  union {
    float in_union;
  };
  int : 3;
};
enum class E { X = 1, Y };
typedef struct {
} Named;

struct Base {
  Base(int);
  int inherited;
};
class K : Base {
public:
  K();
  ~K();
  operator const char *() const;
  template <class T> operator T *();
  static void s(int unnamed_in_a_declaration);
  void m(int p = 0) const;
  static int count;
  static constexpr int limit = 1;
  using Base::Base;
  using Base::inherited;
  friend void friendly(K) {}
  friend void declared_friend(K);
  friend class Later;
  friend class K;
};
struct Two { int a, b; };
void K::s(int n) {
  static int kept;
  extern int external;
  void function(int);
  auto [first, other] = Two{};
  auto lambda = [](int in_lambda) { int local = in_lambda; };
}
int K::count = 0;

template <class T> concept Small = sizeof(T) < 8;
template <class T> struct Vector {
  using value_type = T;
  T data;
};
template <> struct Vector<bool> {};
template <class T> using Alias = Vector<T>;
template <class T> T zero = T();
template <class T> Vector(T) -> Vector<T>;
template struct Vector<int>;
extern "C" {
void c_function(void);
}


struct Polymorphic {
  virtual ~Polymorphic();
  virtual Polymorphic *clone() const;
  virtual operator int();
};
struct Derived : Polymorphic {
  ~Derived();
  Derived *clone() const override;
  operator int() override;
};
void types(const Named &by_reference, E es[2]) {
  Alias<int> **pointer;
  S (*function)();
  auto deduced = Two{};
}

// An explicit or partial specialization is apart from its primary template.
template <class T> struct Primary { int member(T); };
template <> struct Primary<int>;
template <> struct Primary<int> { Primary *self; Primary<char> *other; int member(int); };
template <class T> struct Primary<T *> { int member(T *local); };
template <> int Primary<char>::member(char c) { return c; }
template <class T> T twice(T);
template <> int twice(int);
int use_twice = twice(1);
template <> int twice(int redeclared) { return redeclared; }

// What has no declaration of its own where references point: the operator() of a lambda, and a class that only an
// elaborated specifier declares.
struct Holder { struct Elsewhere *pointer; };
void lambdas() {
  auto bare = [] {};
  void (*converted)() = bare;
  Elsewhere *later;
  __type_pack_element<0, int> builtin;
}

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

// An alias and a deduced variable have the type too; not if the instances of a template disagree. Storage classes.
typedef E Kinds, *KindList[2];
static Over make_over();
extern auto deduced_over = make_over();
decltype(deduced_over) as_declared;
template <int N, template <class> class W> struct Parameters {
  static void set(W<E> value) { auto same = value; auto known = make_over(); }
};
template <class U> void both(U x) { auto differs = x; static auto kept = make_over(); }
void instances() { both(Over()), both(E()); Parameters<1, Primary>::set({}); }
template <class T> struct Sized { enum { three = 3, size = sizeof(T), behind, again = -1 }; };
int sizes = Sized<int>::size + Sized<char>::size;
template <class T> struct Placed { char first; T after; int bits : 3; int more : 4; };
int placed = sizeof(Placed<int>) + sizeof(Placed<double>);

// The parameters in front of a member that is defined outside of its class.
template <int N> struct Outside { struct Inner; };
template <int M> struct Outside<M>::Inner {};

// CHECK: 5:11: A: namespace from 5:1 to 11:1
// CHECK-NEXT: 5:14: B: namespace from 5:1 to 11:1 in 5:11
// CHECK-NEXT: 6:18: v: namespace from 6:1 to 10:1 in 5:14
// CHECK-NEXT: 7:11: : namespace from 7:1 to 9:1 in 6:18
// CHECK-NEXT: 8:5: in_unnamed: variable definition from 8:1 to 8:5 in 7:11
// CHECK-NEXT: 8:17: second: variable definition from 8:1 to 8:17 in 7:11
// CHECK-NEXT: 12:11: C: namespace-alias definition from 12:1 to 12:18
// CHECK-NEXT: 14:8: S: struct -> 15:8 from 14:1 to 14:8
// CHECK-NEXT: 15:8: S: struct definition from 15:1 to 23:1
// CHECK-NEXT: 16:3: : struct definition from 16:3 to 18:3 in 15:8
// CHECK-NEXT: 17:9: in_struct: field definition from 17:5 to 17:9 at 0 in 16:3
// CHECK-NEXT: 18:5: member: field definition from 16:3 to 18:5 at 0 in 15:8 of 16:3
// CHECK-NEXT: 19:3: : union definition from 19:3 to 21:3 in 15:8
// CHECK-NEXT: 20:11: in_union: field definition from 20:5 to 20:11 at 0 in 19:3
// CHECK-NEXT: 24:12: E: enum definition from 24:1 to 24:25
// CHECK-NEXT: 24:16: X: enumerator definition from 24:16 to 24:20 = 1 in 24:12
// CHECK-NEXT: 24:23: Y: enumerator definition from 24:23 to 24:23 = 2 in 24:12
// CHECK-NEXT: 25:9: : struct definition from 25:9 to 26:1
// CHECK-NEXT: 26:3: Named: type-alias definition from 25:1 to 26:3 of 25:9
// CHECK-NEXT: 28:8: Base: struct definition from 28:1 to 31:1
// CHECK-NEXT: 29:3: Base: constructor from 29:3 to 29:11 in 28:8
// CHECK-NEXT: 30:7: inherited: field definition from 30:3 to 30:7 at 0 in 28:8
// CHECK-NEXT: 32:7: K: class definition from 32:1 to 48:1
// CHECK-NEXT: 34:3: K: constructor from 34:3 to 34:5 in 32:7
// CHECK-NEXT: 35:3: ~K: destructor from 35:3 to 35:6 in 32:7
// CHECK-NEXT: 36:3: operator const char*: conversion-func from 36:3 to 36:27 in 32:7
// CHECK-NEXT: 37:19: T: template-type-param definition from 37:13 to 37:19 in 37:22
// CHECK-NEXT: 37:22: operator T*: conversion-func from 37:3 to 37:35 in 32:7
// CHECK-NEXT: 38:15: s: static-method [static] from 38:3 to 38:45 in 32:7
// CHECK-NEXT: 39:8: m: instance-method from 39:3 to 39:21 in 32:7
// CHECK-NEXT: 40:14: count: static-property [static] from 40:3 to 40:14 in 32:7
// CHECK-NEXT: 41:24: limit: static-property definition [static] from 41:3 to 41:32 in 32:7
// CHECK-NEXT: 42:15: Base: using from 42:3 to 42:15 in 32:7
// CHECK-NEXT: 43:15: inherited: using from 43:3 to 43:15 in 32:7
// CHECK-NEXT: 44:15: friendly: function definition from 44:3 to 44:28
// CHECK-NEXT: 45:15: declared_friend: function from 45:3 to 45:32
// CHECK-NEXT: 46:16: Later: class from 46:10 to 46:16
// CHECK-NEXT: 49:8: Two: struct definition from 49:1 to 49:24
// CHECK-NEXT: 49:18: a: field definition from 49:14 to 49:18 at 0 in 49:8
// CHECK-NEXT: 49:21: b: field definition from 49:14 to 49:21 at 32 in 49:8
// CHECK-NEXT: 50:9: s: static-method definition -> 38:15 from 50:1 to 56:1 in 32:7
// CHECK-NEXT: 50:15: n: param definition from 50:11 to 50:15 in 38:15
// CHECK-NEXT: 51:14: kept: variable definition [static] from 51:3 to 51:14 in 38:15
// CHECK-NEXT: 52:14: external: variable [extern] from 52:3 to 52:14
// CHECK-NEXT: 53:8: function: function from 53:3 to 53:20
// CHECK-NEXT: 54:9: first: variable definition from 54:9 to 54:9 in 38:15
// CHECK-NEXT: 54:16: other: variable definition from 54:16 to 54:16 in 38:15
// CHECK-NEXT: 55:8: lambda: variable definition from 55:3 to 55:60 in 38:15 of 55:19
// CHECK-NEXT: 55:19: operator(): instance-method definition from 55:19 to 55:60 in 38:15
// CHECK-NEXT: 55:24: in_lambda: param definition from 55:20 to 55:24 in 38:15
// CHECK-NEXT: 55:41: local: variable definition from 55:37 to 55:49 in 38:15
// CHECK-NEXT: 57:8: count: static-property definition -> 40:14 from 57:1 to 57:16 in 32:7
// CHECK-NEXT: 59:17: T: template-type-param definition from 59:11 to 59:17
// CHECK-NEXT: 59:28: Small: concept definition from 59:1 to 59:48
// CHECK-NEXT: 60:17: T: template-type-param definition from 60:11 to 60:17 in 60:27
// CHECK-NEXT: 60:27: Vector: struct definition from 60:1 to 63:1
// CHECK-NEXT: 61:9: value_type: type-alias definition from 61:3 to 61:22 in 60:27 of 60:17
// CHECK-NEXT: 62:5: data: field definition from 62:3 to 62:5 at 0 in 60:27 of 60:17
// CHECK-NEXT: 64:20: Vector: struct definition from 64:1 to 64:34
// CHECK-NEXT: 65:17: T: template-type-param definition from 65:11 to 65:17
// CHECK-NEXT: 65:26: Alias: type-alias definition from 65:1 to 65:42 of 60:27
// CHECK-NEXT: 66:17: T: template-type-param definition from 66:11 to 66:17
// CHECK-NEXT: 66:22: zero: variable definition from 66:1 to 66:31 of 66:17
// CHECK-NEXT: 67:17: T: template-type-param definition from 67:11 to 67:17 in 60:27
// CHECK-NEXT: 70:6: c_function: function from 70:1 to 70:21
// CHECK-NEXT: 74:8: Polymorphic: struct definition from 74:1 to 78:1
// CHECK-NEXT: 75:11: ~Polymorphic: destructor from 75:3 to 75:24 in 74:8
// CHECK-NEXT: 76:24: clone: instance-method from 76:3 to 76:32 in 74:8
// CHECK-NEXT: 77:11: operator int: conversion-func from 77:3 to 77:24 in 74:8
// CHECK-NEXT: 79:8: Derived: struct definition from 79:1 to 83:1
// CHECK-NEXT: 80:3: ~Derived: destructor from 80:3 to 80:12 in 79:8
// CHECK-NEXT: 80:3: ~Derived -> 75:11 [override]
// CHECK-NEXT: 81:12: clone: instance-method from 81:3 to 81:26 in 79:8
// CHECK-NEXT: 81:12: clone -> 76:24 [override]
// CHECK-NEXT: 82:3: operator int: conversion-func from 82:3 to 82:18 in 79:8
// CHECK-NEXT: 82:3: operator int -> 77:11 [override]
// CHECK-NEXT: 84:6: types: function definition from 84:1 to 88:1
// CHECK-NEXT: 84:25: by_reference: param definition from 84:12 to 84:25 in 84:6 of 26:3
// CHECK-NEXT: 84:41: es: param definition from 84:39 to 84:45 in 84:6 of 24:12
// CHECK-NEXT: 85:16: pointer: variable definition from 85:3 to 85:16 in 84:6 of 65:26
// CHECK-NEXT: 86:7: function: variable definition from 86:3 to 86:17 in 84:6
// CHECK-NEXT: 87:8: deduced: variable definition from 87:3 to 87:22 in 84:6 of 49:8
// CHECK-NEXT: 91:17: T: template-type-param definition from 91:11 to 91:17 in 91:27
// CHECK-NEXT: 91:27: Primary: struct definition from 91:1 to 91:52
// CHECK-NEXT: 91:41: member: instance-method from 91:37 to 91:49 in 91:27
// CHECK-NEXT: 92:20: Primary: struct -> 93:20 from 92:1 to 92:31
// CHECK-NEXT: 93:20: Primary: struct definition from 93:1 to 93:89
// CHECK-NEXT: 93:44: self: field definition from 93:35 to 93:44 at 0 in 93:20 of 93:20
// CHECK-NEXT: 93:65: other: field definition from 93:50 to 93:65 at 64 in 93:20 of 91:27
// CHECK-NEXT: 93:76: member: instance-method from 93:72 to 93:86 in 93:20
// CHECK-NEXT: 94:17: T: template-type-param definition from 94:11 to 94:17 in 94:27
// CHECK-NEXT: 94:27: Primary: struct definition from 94:1 to 94:64
// CHECK-NEXT: 94:46: member: instance-method from 94:42 to 94:61 in 94:27
// CHECK-NEXT: 95:32: member: instance-method definition from 95:1 to 95:59 in 91:27
// CHECK-NEXT: 95:44: c: param definition from 95:39 to 95:44 in 95:32
// CHECK-NEXT: 96:17: T: template-type-param definition from 96:11 to 96:17 in 96:22
// CHECK-NEXT: 96:22: twice: function from 96:1 to 96:29
// CHECK-NEXT: 97:17: twice: function from 97:1 to 97:26
// CHECK-NEXT: 98:5: use_twice: variable definition from 98:1 to 98:24
// CHECK-NEXT: 99:17: twice: function definition -> 97:17 from 99:1 to 99:60
// CHECK-NEXT: 99:27: redeclared: param definition from 99:23 to 99:27 in 97:17
// CHECK-NEXT: 103:8: Holder: struct definition from 103:1 to 103:44
// CHECK-NEXT: 103:24: Elsewhere: struct from 103:17 to 103:24
// CHECK-NEXT: 103:35: pointer: field definition from 103:17 to 103:35 at 0 in 103:8 of 103:24
// CHECK-NEXT: 104:6: lambdas: function definition from 104:1 to 109:1
// CHECK-NEXT: 105:8: bare: variable definition from 105:3 to 105:19 in 104:6 of 105:18
// CHECK-NEXT: 105:18: operator(): instance-method definition from 105:18 to 105:19 in 104:6
// CHECK-NEXT: 106:10: converted: variable definition from 106:3 to 106:25 in 104:6
// CHECK-NEXT: 107:14: later: variable definition from 107:3 to 107:14 in 104:6 of 103:24
// CHECK-NEXT: 108:31: builtin: variable definition from 108:3 to 108:31 in 104:6
// CHECK-NEXT: 112:8: Over: struct definition from 112:1 to 112:65
// CHECK-NEXT: 112:20: m: instance-method from 112:15 to 112:25 in 112:8
// CHECK-NEXT: 112:33: m: instance-method from 112:28 to 112:41 in 112:8
// CHECK-NEXT: 112:49: m: instance-method from 112:44 to 112:62 in 112:8
// CHECK-NEXT: 113:6: overloaded: function from 113:1 to 113:20
// CHECK-NEXT: 113:28: overloaded: function from 113:23 to 113:45
// CHECK-NEXT: 114:6: later: function from 114:1 to 114:18
// CHECK-NEXT: 115:11: space: namespace from 115:1 to 115:99
// CHECK-NEXT: 115:25: Made: class -> 116:25 from 115:19 to 115:25 in 115:11
// CHECK-NEXT: 115:47: E: template-type-param definition from 115:41 to 115:47 in 115:55
// CHECK-NEXT: 115:55: make: function from 115:31 to 115:61 in 115:11
// CHECK-NEXT: 115:80: E: template-type-param definition from 115:74 to 115:80 in 115:88
// CHECK-NEXT: 115:88: make: function from 115:64 to 115:96 in 115:11
// CHECK-NEXT: 116:11: space: namespace -> 115:11 from 116:1 to 116:84
// CHECK-NEXT: 116:25: Made: class definition from 116:19 to 116:81 in 115:11
// CHECK-NEXT: 116:48: E: template-type-param definition from 116:42 to 116:48 in 116:25
// CHECK-NEXT: 116:70: make: function -> 115:88 from 116:32 to 116:78 in 115:11
// CHECK-NEXT: 117:7: Friends: class definition from 117:1 to 123:1
// CHECK-NEXT: 118:21: m: instance-method -> 112:20 from 118:3 to 118:26 in 112:8
// CHECK-NEXT: 119:21: m: instance-method -> 112:33 from 119:3 to 119:29 in 112:8
// CHECK-NEXT: 120:17: overloaded: function -> 113:28 from 120:3 to 120:34
// CHECK-NEXT: 121:15: overloaded: function -> 113:6 from 121:3 to 121:29
// CHECK-NEXT: 122:15: later: function definition -> 114:6 from 122:3 to 122:40
// CHECK-NEXT: 122:27: o: param definition from 122:21 to 122:27 in 114:6 of 112:8
// CHECK-NEXT: 126:11: Kinds: type-alias definition from 126:1 to 126:11 of 24:12
// CHECK-NEXT: 126:19: KindList: type-alias definition from 126:1 to 126:29 of 24:12
// CHECK-NEXT: 127:13: make_over: function [static] from 127:1 to 127:23
// CHECK-NEXT: 128:13: deduced_over: variable definition [extern] from 128:1 to 128:38 of 112:8
// CHECK-NEXT: 129:24: as_declared: variable definition from 129:1 to 129:24 of 112:8
// CHECK-NEXT: 130:15: N: non-type-template-param definition from 130:11 to 130:15 in 130:51
// CHECK-NEXT: 130:41: W: template-template-param definition from 130:18 to 130:41 in 130:51
// CHECK-NEXT: 130:51: Parameters: struct definition from 130:1 to 132:1
// CHECK-NEXT: 131:15: set: static-method definition [static] from 131:3 to 131:78 in 130:51
// CHECK-NEXT: 131:24: value: param definition from 131:19 to 131:24 in 131:15 of 130:41
// CHECK-NEXT: 131:38: same: variable definition from 131:33 to 131:45 in 131:15 of 91:27
// CHECK-NEXT: 131:57: known: variable definition from 131:52 to 131:75 in 131:15 of 112:8
// CHECK-NEXT: 133:17: U: template-type-param definition from 133:11 to 133:17 in 133:25
// CHECK-NEXT: 133:25: both: function definition from 133:1 to 133:87
// CHECK-NEXT: 133:32: x: param definition from 133:30 to 133:32 in 133:25 of 133:17
// CHECK-NEXT: 133:42: differs: variable definition from 133:37 to 133:52 in 133:25
// CHECK-NEXT: 133:67: kept: variable definition [static] from 133:55 to 133:84 in 133:25 of 112:8
// CHECK-NEXT: 134:6: instances: function definition from 134:1 to 134:78
// CHECK-NEXT: 135:17: T: template-type-param definition from 135:11 to 135:17 in 135:27
// CHECK-NEXT: 135:27: Sized: struct definition from 135:1 to 135:93
// CHECK-NEXT: 135:35: : enum definition from 135:35 to 135:90 in 135:27
// CHECK-NEXT: 135:42: three: enumerator definition from 135:42 to 135:50 = 3 in 135:35
// The instances disagree on the second value and those behind it, up to the next that depends on nothing.
// CHECK-NEXT: 135:53: size: enumerator definition from 135:53 to 135:68 in 135:35
// CHECK-NEXT: 135:71: behind: enumerator definition from 135:71 to 135:71 in 135:35
// CHECK-NEXT: 135:79: again: enumerator definition from 135:79 to 135:88 = -1 in 135:35
// CHECK-NEXT: 136:5: sizes: variable definition from 136:1 to 136:45
// CHECK-NEXT: 137:17: T: template-type-param definition from 137:11 to 137:17 in 137:27
// CHECK-NEXT: 137:27: Placed: struct definition from 137:1 to 137:85
// CHECK-NEXT: 137:41: first: field definition from 137:36 to 137:41 at 0 in 137:27
// A field has no offset if the instances disagree on it.
// CHECK-NEXT: 137:50: after: field definition from 137:48 to 137:50 in 137:27 of 137:17
// CHECK-NEXT: 137:61: bits: field definition from 137:57 to 137:68 in 137:27
// CHECK-NEXT: 137:75: more: field definition from 137:71 to 137:82 in 137:27
// CHECK-NEXT: 138:5: placed: variable definition from 138:1 to 138:57
// CHECK-NEXT: 141:15: N: non-type-template-param definition from 141:11 to 141:15 in 141:25
// CHECK-NEXT: 141:25: Outside: struct definition from 141:1 to 141:49
// CHECK-NEXT: 141:42: Inner: struct -> 142:37 from 141:35 to 141:42 in 141:25
// CHECK-NEXT: 142:15: M: non-type-template-param definition from 142:11 to 142:15
// CHECK-NEXT: 142:37: Inner: struct definition from 142:18 to 142:44 in 141:25
// The class of a structured binding.
int bind(Two (&pairs)[1]) {
  auto &[part] = pairs;
  return sizeof(part);
}
// CHECK-NEXT: 319:5: bind: function definition from 319:1 to 322:1
// CHECK-NEXT: 319:16: pairs: param definition from 319:10 to 319:24 in 319:5 of 49:8
// CHECK-NEXT: 320:10: part: variable definition from 320:10 to 320:10 in 319:5 of 49:8
// CHECK-NOT: {{.}}
