// Jumps past initializations, values of case, names that a condition or a parameter has.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct T {
  ~T();
};
struct E {};
struct C {
  C();
};
int f(int a) {
  int a; // expected-error {{redefinition of 'a}}
  return 0;
}
int f2(int a) {
  {
    int a;
  }
  return 0;
}
int f3(int a) {
  struct a {};
  extern int f(int a);
  return 0;
}
int f4(int a) {
  typedef int a; // expected-error {{redefinition of 'a}}
  return 0;
}
auto l = [](int a) { int a = 1; }; // expected-error {{redefinition of 'a}}
void g(int n) {
  goto a;
  int x;
a:;
  goto b;
  E e;
b:;
  goto c; // expected-error {{cannot jump from this goto statement to its label}}
  T t;
c:;
  goto d; // expected-error {{cannot jump from this goto statement to its label}}
  C c1;
d:;
  goto e1;
  static T st;
e1:;
  goto f1;
  static int si = n;
f1:;
  goto g1; // expected-error {{cannot jump from this goto statement to its label}}
  int &r = n;
g1:;
  goto h; // expected-error {{cannot jump from this goto statement to its label}}
  int arr[2] = {};
h:;
  asm goto("" : : : : asm1); // expected-error {{cannot jump from this asm goto statement to one of its possible targets}}
  int after_asm = 1;
asm1:;
  goto i; // expected-error {{cannot jump from this goto statement to its label}}
  {
    int k = 1;
  i:;
  }
  {
    int k = 1;
    goto j;
  }
j:;
k:
  int kk = 1;
  goto k;
  goto l1; // expected-error {{cannot jump from this goto statement to its label}}
  auto lam = [] {
    goto q;
  q:;
  };
l1:;
  if (int z = 1) {
    goto m;
  } else {
  m:;
  }
  goto n1; // expected-error {{cannot jump from this goto statement to its label}}
  if (int z = 1) {
  n1:;
  }
  goto o; // expected-error {{cannot jump from this goto statement to its label}}
  for (int z = 1;;) {
  o:
    break;
  }
  goto p;
  for (int z;;) {
  p:
    break;
  }
  goto s; // expected-error {{cannot jump from this goto statement to its label}}
  if constexpr (true) {
  s:;
  }
  goto u; // expected-error {{cannot jump from this goto statement to its label}}
  int w = ({
    u:;
      1;
  });
  goto v;
  while (n) {
  v:;
  }
  switch (n) {
    int q;
  case 1:
    q = 1;
    break;
  default:
    q = 2;
  }
  switch (n) {
  case 2:
    int q = 1;
  }
  switch (n) {
  case 2:
    int q = 1;
  default:; // expected-error {{cannot jump from switch statement to this case label}}
  }
  switch (n) {
  case 2: {
    int q = 1;
  }
  default:;
  }
  switch (n) {
    try {
    case 3:; // expected-error {{cannot jump from switch statement to this case label}}
    } catch (...) {
    }
  }
  switch (int q = 1) { case 1:; }
  switch (n) {
    for (int q = 1;;) {
    case 1:; // expected-error {{cannot jump from switch statement to this case label}}
    }
  }
  switch (n) {
  case 1:
  case 0x7fffffff:
  case -1:
  case 'a':
  case 97:; // expected-error {{duplicate case value '97}}
  }
  switch (n) {
  case 1 ... 3:
  case 4 ... 6:
  case 6 ... 7:; // expected-error {{duplicate case value '6}}
  }
  try {
    goto w1; // expected-error {{cannot jump from this goto statement to its label}}
  } catch (...) {
  w1:;
  }
  try {
  w2:;
  } catch (int i) {
    goto w2; // expected-error {{cannot jump from this goto statement to its label}}
  }
  constexpr int cc = 1;
}
enum K { ka, kb = 0, kc };
void h(K k, unsigned long u) {
  switch (k) {
  case ka:
  case kc:;
  }
  switch (u) {
  case ~0ul:
  case -1:; // expected-error {{case value evaluates to -1, which cannot be narrowed to type 'unsigned long}} expected-error {{duplicate case value '18446744073709551615}}
  }
}
template <class A> void tt(int n) {
  switch (n) {
  case sizeof(A):
  case 4:; // expected-error {{duplicate case value '4}}
  }
  goto x; // expected-error {{cannot jump from this goto statement to its label}}
  A a;
x:;
}
template void tt<char>(int);
template void tt<int>(int);
template void tt<T>(int);
namespace values {
enum class K { a, b };
enum U { ua };
struct S {
  operator int();
  operator long();
};
struct S1 {
  constexpr operator int() const { return 1; }
};
struct S2 {
  explicit operator int() const;
};
void f(K k, U u, int i, char c, unsigned n, bool b, S s, S1 s1, S2 s2, int *p) {
  switch (k) { case 1:; } // expected-error {{value of type 'int' is not implicitly convertible to}}
  switch (k) {
  case K::a:
  case K::b:;
  }
  switch (k) {
  case K::a:
  }
  switch (i) { case K::a:; } // expected-error {{value of type 'values::K' is not implicitly convertible to 'int}}
  switch (i) { case ua:; }
  switch (u) { case 5:; }
  switch (u) { case K::a:; } // expected-error {{value of type 'values::K' is not implicitly convertible to 'int}}
  switch (c) { case 300:; }
  switch (n) { case -1:; } // expected-error {{case value evaluates to -1, which cannot be narrowed to type 'unsigned int}}
  switch (n) { case 0x1ffffffffl:; } // expected-error {{case value evaluates to 8589934591, which cannot be narrowed to type 'unsigned int}}
  switch (n) { case 1ul:; }
  switch (i) { case 0xffffffffu:; } // expected-error {{case value evaluates to 4294967295, which cannot be narrowed to type 'int}}
  switch (b) {
  case true:
  case false:;
  }
  switch (b) { case 2:; }
  switch (i) { case S1():; }
  switch (i) { case true:; }
  switch (i) { case 'a':; }
  switch (i) { case 1.0:; } // expected-error {{conversion from 'double' to 'int' is not allowed in a converted constant expression}}
  switch (i) { case nullptr:; } // expected-error {{value of type 'std::nullptr_t' is not implicitly convertible to 'int}}
  switch (i) { case p:; } // expected-error {{value of type 'int *' is not implicitly convertible to 'int}}
  switch (s1) { case 1:; }
  switch (p) { case 0:; } // expected-error {{statement requires expression of integer type ('int *' invalid)}}
}
} // namespace values
