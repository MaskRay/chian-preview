// RUN: %S/Inputs/verify.py %s
// What nothing uses, but is right. expected-no-diagnostics
namespace body_of_instance {
template <class T> struct B {
  int g() { return T::nothing; }
};
B<int> b;
} // namespace body_of_instance
namespace complete {
struct U;
struct U {};
template <class T> struct X {
  using type = int;
  T m;
};
X<U>::type i;
} // namespace complete
namespace constant {
  constexpr int h(int x) { return x + 1; }
  inline int f() {
    constexpr int y = h(2);
    return y;
  }
  inline int g() {
    static_assert(h(3) == 4);
    return 0;
  }
} // namespace constant
namespace default_arg_unused {
template <class T> struct A {
  void f(int x = T::nothing);
};
A<int> a;
} // namespace default_arg_unused
namespace field_init_unused {
template <class T> struct A {
  int x = T::nothing;
};
A<int> *p;
int i = sizeof(A<int>);
} // namespace field_init_unused
namespace local {
void f() {
  static int s;
  enum { e = 3 };
  struct A {
    int x = s + e;
    void g(int y = e) {}
  };
  auto l = [](int a = sizeof(A)) { return a; };
  l();
}
} // namespace local
namespace members {
struct A {
  int f() { return g(); }
  int g() { return x; }
  int x = 3;
  A *p = this;
  void h(int y = k()) {}
  static int k();
};
} // namespace members
namespace nested_class {
struct U;
template <class T> struct X {
  using type = int;
  struct N {
    T m;
  };
};
X<U>::type i;
} // namespace nested_class
namespace not_instantiated {
struct U;
template <class T> struct Y {
  T m;
};
template <class T> struct X {
  using type = int;
  T m;
};
int g(X<U> *p);
void h(X<U> *p) { using Q = X<U>; }
} // namespace not_instantiated
namespace pointer {
struct U;
template <class T> struct Y {
  T m;
};
template <class T> struct X {
  using type = int;
  T *m;
};
X<U>::type i;
} // namespace pointer
namespace self {
template <class T> struct X {
  using type = int;
  X *next;
  X &r;
  X f(X);
  static X s;
};
X<int>::type i;
} // namespace self
namespace specialized {
template <class T> struct Y;
template <class T> struct X {
  using type = int;
  Y<T> m;
};
template <> struct Y<int> {};
X<int>::type i;
} // namespace specialized
namespace static_member {
struct U;
template <class T> struct X {
  using type = int;
  static T m;
};
X<U>::type i;
} // namespace static_member
namespace unevaluated {
template <class T> int g() { return T::nothing; }
inline int f() { return sizeof(g<int>()); }
} // namespace unevaluated
namespace body_field_template {
template <class T> int g(T) { return T::nothing; }
struct A {
  int x = g(1);
};
} // namespace body_field_template
namespace deleted_delete {
struct D {
  void operator delete(void *) = delete;
  virtual ~D();
};
template <class T> struct X : D {
  using type = int;
  virtual ~X() {}
  T m;
};
X<int>::type i;
} // namespace deleted_delete
namespace large_nested {
template <class T> struct Y {
  T m[1u << 31];
};
template <class T> struct Z {
  Y<T> m[1u << 31];
};
template <class T> struct X {
  using type = int;
  Z<T> m;
};
X<int>::type i;
} // namespace large_nested
