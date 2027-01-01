// RUN: %S/Inputs/verify.py %s -std=c++20
// Bodies of templates that nothing uses.
namespace std {
template <class T> struct vector {
  void push_back(T);
  T *begin();
  T *end();
};
} // namespace std
struct Plain {
  int a;
  void g();
};
namespace N {
int known;
template <class T> void h(T);
} // namespace N
template <class T> int f1(T t, int n, int *q) {
  undeclared1; // expected-error {{use of undeclared identifier 'undeclared1}}
  t + undeclared2; // expected-error {{use of undeclared identifier 'undeclared2}}
  int i = "x"; // expected-error {{cannot initialize a variable of type 'int' with an lvalue of type 'const char[2]}}
  n.foo(); // expected-error {{member reference base type 'int' is not a structure or union}}
  q - &i;
  *n; // expected-error {{indirection requires pointer operand ('int' invalid)}}
  N::known + t;
  std::vector<T> v;
  v.push_back(undeclared3); // expected-error {{use of undeclared identifier 'undeclared3}}
  for (auto &x : v) {
    x + n;
    n + undeclared4; // expected-error {{use of undeclared identifier 'undeclared4}}
  }
  for (int k = 0; k < n; ++k)
    if (k == t)
      break;
    else
      continue;
  auto l = [&](int z) { return z + t; };
  adl(t);
  noadl(); // expected-error {{use of undeclared identifier 'noadl}}
  if (T x = t)
    return x + undeclared5; // expected-error {{use of undeclared identifier 'undeclared5}}
  Plain p;
  p.a = t;
  p.b = 1; // expected-error {{no member named 'b' in 'Plain}}
  typename T::type y = T::make(n);
  y.foo(undeclared6); // expected-error {{use of undeclared identifier 'undeclared6}}
  switch (n) {
  case T::value:
    return 1;
  case 3:
    undeclared7; // expected-error {{use of undeclared identifier 'undeclared7}}
  }
  const int c = sizeof(T);
  int arr[c];
  static_assert(c == 4);
  return n;
}
template <class T> struct C : Plain {
  int m;
  T u;
  enum { E1, E2 };
  void f(int k) {
    m = k + undeclared8; // expected-error {{use of undeclared identifier 'undeclared8}}
    u = E1;
    a = 1;
    g();
    this->zz = 2; // expected-error {{no member named 'zz' in 'C<T>}}
  }
  template <class U> void h(U w) {
    w + m + undeclared9; // expected-error {{use of undeclared identifier 'undeclared9}}
    undeclared10; // expected-error {{use of undeclared identifier 'undeclared10}}
    int i = "s"; // expected-error {{cannot initialize a variable of type 'int' with an lvalue of type 'const char[2]}}
  }
  C() : m(undeclared11), u(3) {} // expected-error {{use of undeclared identifier 'undeclared11}}
  struct In {
    int q;
    void z() { q = undeclared12; } // expected-error {{use of undeclared identifier 'undeclared12}}
  };
};
template <class T> struct D : C<T> {
  void f() {
    m1; // expected-error {{use of undeclared identifier 'm1}}
    this->m = 1;
    call(1); // expected-error {{use of undeclared identifier 'call}}
  }
};
namespace outside {
struct Base {
  int b;
  void bf();
};
template <class T> struct A : Base {
  int x = undeclared1; // expected-error {{use of undeclared identifier 'undeclared1}}
  T y = T(undeclared2); // expected-error {{use of undeclared identifier 'undeclared2}}
  int z = x + b;
  static constexpr int k = sizeof(T) + undeclared3; // expected-error {{use of undeclared identifier 'undeclared3}}
  int m1 = 1, m2 = undeclared4; // expected-error {{use of undeclared identifier 'undeclared4}}
  void f(T a);
  template <class U> void g(U u);
  static int s;
  struct In;
  struct Def;
  A(int);
  void h() {
    this->x = this->b;
    this->none = 1; // expected-error {{no member named 'none' in}}
    this->bf();
    this->f(y);
    this->template g<int>(1);
    struct L {
      int q;
      void r() { this->q = 1; }
    };
  }
  void h2() {
  }
};
template <class U> void A<U>::f(U a) {
  a = undeclared5; // expected-error {{use of undeclared identifier 'undeclared5}}
  x = m1 + m2;
  this->none3; // expected-error {{no member named 'none3' in}}
  U u2;
  h();
  In i;
}
template <class U> template <class V> void A<U>::g(V u) {
  u = undeclared6; // expected-error {{use of undeclared identifier 'undeclared6}}
  x = u;
  s = 2;
  V v;
  U w;
}
template <class U> int A<U>::s = undeclared7; // expected-error {{use of undeclared identifier 'undeclared7}}
template <class U> struct A<U>::Def {
  int dd;
  void df() {
    dd = undeclared8; // expected-error {{use of undeclared identifier 'undeclared8}}
    this->dd = 1;
  }
  void later();
};
template <class U> void A<U>::Def::later() {
  dd = 1;
  undeclared9; // expected-error {{use of undeclared identifier 'undeclared9}}
}
template <class U> A<U>::A(int i) : x(undeclared10), y(i) { x = i; } // expected-error {{use of undeclared identifier 'undeclared10}}
template <class T> struct B : A<T> {
  void f() {
    this->anything = 1;
    this->x = 2;
  }
  struct N {
    int q;
  };
};
template <class T> struct A<T *> {
  int p;
  void f();
};
template <class Q> void A<Q *>::f() {
  p = 1;
  x = 2; // expected-error {{use of undeclared identifier 'x}}
  Q *q = p;
}
} // namespace outside
// What only an instance knows is no error.
namespace open {
struct Friend {
  template <class T> friend struct User;
private:
  static int secret;
};
struct Known {
  int k;
  void g();
protected:
  int hidden;
};
struct Other {
  void o();
};
template <class T> struct Lib {
  typedef T type;
  struct Data {
    int d;
  };
};
template <class T, class F, F f> struct Holds {};
struct Overloaded {
  int over();
  void over(int);
};
template <class T> struct User : T, Lib<T> {
  using typename Lib<T>::type;
  using T::member;
  using typename T::nested;
  type value;
  User(T a) : T{a}, value(a) {}
  template <class... Args> User(int, Args... args) : Lib<T>{args...} {}
  ~User() { value.reset(); }
  operator bool() const;
  type f(T t, int k) {
    member(1);
    this->member = Friend::secret;
    nested n = k;
    typename User::Data data;
    data.d = 1;
    Other::o();
    if (!operator bool() || !t)
      return type();
    extern T elsewhere;
    auto [a, b] = t.pair();
    auto x = a, y = b;
    union {
      T first;
      int second;
    };
    first = t, second = k;
    switch (t.kind()) {
    case 1:
    case T::two:
      break;
    }
    struct Local {
      T inner;
      int size() { return inner.size() + sizeof(T); }
    };
    Local l{t};
    static_assert(sizeof(int) == 1);
    return l.inner;
  }
};
template <class C, class R> void pointer(R (C::*)()) { Holds<C, R (C::*)(), &Overloaded::over> h; }
template <class T> T nothing(bool b) {
  if (b)
    return;
  Known k;
  return k.hidden; // expected-error {{'hidden' is a protected member of 'open::Known'}}
}
template <class T> void ranges(T t) {
  for (auto [a, b] : t.all())
    a + b + undeclared1; // expected-error {{use of undeclared identifier 'undeclared1}}
}
template <class T> int branch(T t) {
  if constexpr (sizeof(T) == 1)
    return Known().hidden; // expected-error {{'hidden' is a protected member of 'open::Known'}}
  return t;
}
int four = branch(4);
} // namespace open
// Parameters that are references have the same type in all instances.
template <class T> void references(Plain &p, const Plain &c, Plain &&r, const Plain *q, T t) {
  p.b; // expected-error {{no member named 'b' in '}}
  c.b; // expected-error {{no member named 'b' in '}}
  r.b; // expected-error {{no member named 'b' in '}}
  q->b; // expected-error {{no member named 'b' in '}}
  p.a + c.a + t;
  auto &a = p.a;
  a.b; // expected-error {{member reference base type 'int' is not a structure or union}}
}
namespace known_operands {
struct B {
  template <class T> B(T);
};
template <class T> void g(T x) {
  later(B(x)); // expected-error {{use of undeclared identifier 'later'}}
}
void later(B);
template void g(int); // expected-note 0+{{in instantiation of}}
} // namespace known_operands

// A condition names the variable that it declares, whose class template the dependent initializer tells.
namespace conditions_with_deduced_classes {
template <class T> struct Lock {
  Lock(T &);
  explicit operator bool() const;
};
template <class T> void f(T x) {
  if (Lock a{x}) {}
  if (Lock a = x) {}
  while (Lock a{x}) {}
  for (; Lock a{x};) {}
}
} // namespace conditions_with_deduced_classes
