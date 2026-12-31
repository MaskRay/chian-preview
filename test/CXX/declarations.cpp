// -print-references also prints each declaration: its kind, extent and parent.
// RUN: lamvil++ -std=c++20 -fno-clang -fsyntax-only -print-references %s | sed 's/[^ ]*declarations.cpp://g' | grep ' from ' | FileCheck %s --match-full-lines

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

// CHECK: 4:11: A: namespace from 4:1 to 10:1
// CHECK-NEXT: 4:14: B: namespace from 4:1 to 10:1 in 4:11
// CHECK-NEXT: 5:18: v: namespace from 5:1 to 9:1 in 4:14
// CHECK-NEXT: 6:11: : namespace from 6:1 to 8:1 in 5:18
// CHECK-NEXT: 7:5: in_unnamed: variable definition from 7:1 to 7:5 in 6:11
// CHECK-NEXT: 7:17: second: variable definition from 7:1 to 7:17 in 6:11
// CHECK-NEXT: 11:11: C: namespace-alias definition from 11:1 to 11:18
// CHECK-NEXT: 13:8: S: struct -> 14:8 from 13:1 to 13:8
// CHECK-NEXT: 14:8: S: struct definition from 14:1 to 22:1
// CHECK-NEXT: 15:3: : struct definition from 15:3 to 17:3 in 14:8
// CHECK-NEXT: 16:9: in_struct: field definition from 16:5 to 16:9 in 15:3
// CHECK-NEXT: 17:5: member: field definition from 15:3 to 17:5 in 14:8
// CHECK-NEXT: 18:3: : union definition from 18:3 to 20:3 in 14:8
// CHECK-NEXT: 19:11: in_union: field definition from 19:5 to 19:11 in 18:3
// CHECK-NEXT: 23:12: E: enum definition from 23:1 to 23:25
// CHECK-NEXT: 23:16: X: enumerator definition from 23:16 to 23:20 in 23:12
// CHECK-NEXT: 23:23: Y: enumerator definition from 23:23 to 23:23 in 23:12
// CHECK-NEXT: 24:9: : struct definition from 24:9 to 25:1
// CHECK-NEXT: 25:3: Named: type-alias definition from 24:1 to 25:3
// CHECK-NEXT: 27:8: Base: struct definition from 27:1 to 30:1
// CHECK-NEXT: 28:3: Base: constructor from 28:3 to 28:11 in 27:8
// CHECK-NEXT: 29:7: inherited: field definition from 29:3 to 29:7 in 27:8
// CHECK-NEXT: 31:7: K: class definition from 31:1 to 47:1
// CHECK-NEXT: 33:3: K: constructor from 33:3 to 33:5 in 31:7
// CHECK-NEXT: 34:3: ~K: destructor from 34:3 to 34:6 in 31:7
// CHECK-NEXT: 35:3: operator const char*: conversion-func from 35:3 to 35:27 in 31:7
// CHECK-NEXT: 36:22: operator T*: conversion-func from 36:3 to 36:35 in 31:7
// CHECK-NEXT: 37:15: s: static-method from 37:3 to 37:45 in 31:7
// CHECK-NEXT: 38:8: m: instance-method from 38:3 to 38:21 in 31:7
// CHECK-NEXT: 39:14: count: static-property from 39:3 to 39:14 in 31:7
// CHECK-NEXT: 40:24: limit: static-property definition from 40:3 to 40:32 in 31:7
// CHECK-NEXT: 41:15: Base: using from 41:3 to 41:15 in 31:7
// CHECK-NEXT: 42:15: inherited: using from 42:3 to 42:15 in 31:7
// CHECK-NEXT: 43:15: friendly: function definition from 43:3 to 43:28
// CHECK-NEXT: 44:15: declared_friend: function from 44:3 to 44:32
// CHECK-NEXT: 45:16: Later: class from 45:10 to 45:16
// CHECK-NEXT: 48:8: Two: struct definition from 48:1 to 48:24
// CHECK-NEXT: 48:18: a: field definition from 48:14 to 48:18 in 48:8
// CHECK-NEXT: 48:21: b: field definition from 48:14 to 48:21 in 48:8
// CHECK-NEXT: 49:9: s: static-method definition -> 37:15 from 49:1 to 55:1 in 31:7
// CHECK-NEXT: 49:15: n: param definition from 49:11 to 49:15 in 37:15
// CHECK-NEXT: 50:14: kept: variable definition from 50:3 to 50:14 in 37:15
// CHECK-NEXT: 51:14: external: variable from 51:3 to 51:14
// CHECK-NEXT: 52:8: function: function from 52:3 to 52:20
// CHECK-NEXT: 53:9: first: variable definition from 53:9 to 53:9 in 37:15
// CHECK-NEXT: 53:16: other: variable definition from 53:16 to 53:16 in 37:15
// CHECK-NEXT: 54:8: lambda: variable definition from 54:3 to 54:60 in 37:15
// CHECK-NEXT: 54:19: operator(): instance-method definition from 54:19 to 54:60 in 37:15
// CHECK-NEXT: 54:24: in_lambda: param definition from 54:20 to 54:24 in 37:15
// CHECK-NEXT: 54:41: local: variable definition from 54:37 to 54:49 in 37:15
// CHECK-NEXT: 56:8: count: static-property definition -> 39:14 from 56:1 to 56:16 in 31:7
// CHECK-NEXT: 58:28: Small: concept definition from 58:1 to 58:48
// CHECK-NEXT: 59:27: Vector: struct definition from 59:1 to 62:1
// CHECK-NEXT: 60:9: value_type: type-alias definition from 60:3 to 60:22 in 59:27
// CHECK-NEXT: 61:5: data: field definition from 61:3 to 61:5 in 59:27
// CHECK-NEXT: 63:20: Vector: struct definition from 63:1 to 63:34
// CHECK-NEXT: 64:26: Alias: type-alias definition from 64:1 to 64:42
// CHECK-NEXT: 65:22: zero: variable definition from 65:1 to 65:31
// CHECK-NEXT: 69:6: c_function: function from 69:1 to 69:21
// CHECK-NEXT: 73:27: Primary: struct definition from 73:1 to 73:52
// CHECK-NEXT: 73:41: member: instance-method from 73:37 to 73:49 in 73:27
// CHECK-NEXT: 74:20: Primary: struct -> 75:20 from 74:1 to 74:31
// CHECK-NEXT: 75:20: Primary: struct definition from 75:1 to 75:89
// CHECK-NEXT: 75:44: self: field definition from 75:35 to 75:44 in 75:20
// CHECK-NEXT: 75:65: other: field definition from 75:50 to 75:65 in 75:20
// CHECK-NEXT: 75:76: member: instance-method from 75:72 to 75:86 in 75:20
// CHECK-NEXT: 76:27: Primary: struct definition from 76:1 to 76:64
// CHECK-NEXT: 76:46: member: instance-method from 76:42 to 76:61 in 76:27
// CHECK-NEXT: 77:32: member: instance-method definition from 77:1 to 77:59 in 73:27
// CHECK-NEXT: 77:44: c: param definition from 77:39 to 77:44 in 77:32
// CHECK-NEXT: 78:22: twice: function from 78:1 to 78:29
// CHECK-NEXT: 79:17: twice: function from 79:1 to 79:26
// CHECK-NEXT: 80:5: use_twice: variable definition from 80:1 to 80:24
// CHECK-NEXT: 81:17: twice: function definition -> 79:17 from 81:1 to 81:60
// CHECK-NEXT: 81:27: redeclared: param definition from 81:23 to 81:27 in 79:17
// CHECK-NEXT: 85:8: Holder: struct definition from 85:1 to 85:44
// CHECK-NEXT: 85:24: Elsewhere: struct from 85:17 to 85:24
// CHECK-NEXT: 85:35: pointer: field definition from 85:17 to 85:35 in 85:8
// CHECK-NEXT: 86:6: lambdas: function definition from 86:1 to 91:1
// CHECK-NEXT: 87:8: bare: variable definition from 87:3 to 87:19 in 86:6
// CHECK-NEXT: 87:18: operator(): instance-method definition from 87:18 to 87:19 in 86:6
// CHECK-NEXT: 88:10: converted: variable definition from 88:3 to 88:25 in 86:6
// CHECK-NEXT: 89:14: later: variable definition from 89:3 to 89:14 in 86:6
// CHECK-NEXT: 90:31: builtin: variable definition from 90:3 to 90:31 in 86:6
// CHECK-NOT: {{.}}
