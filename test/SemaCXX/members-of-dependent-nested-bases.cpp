// Another member of the template around is a base that depends on its parameters: only an instance finds its members
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <class T> struct X {
  struct A {
    int m;
    static int s;
    typedef int ty;
    int f();
    template <class U> struct Tm {};
    template <class U> static int tf(U);
    enum E { e1 };
    struct In {
      int n;
    };
  };
  struct D : A {
    int g1() { return m; }
    int g2() { return this->m + A::m + D::m; }
    int g3() { return f(); }
    int g4() { return this->f() + A::f(); }
    int g5() { return s + e1; } // expected-error {{use of undeclared identifier 'e1'}} // expected-error {{use of undeclared identifier 's'}}
    int g6() { return A::s + A::e1 + D::s; }
    ty x1; // expected-error {{unknown type name 'ty'}}
    typename A::ty x2;
    typename D::ty x3;
    Tm<int> x4; // expected-error {{no template named 'Tm'}}
    typename A::template Tm<int> x5;
    int g7(T t) { return tf(t); }
    int g8() { return tf(1); } // expected-error {{use of undeclared identifier 'tf'}}
    int g9() { return A::template tf<int>(1) + this->template tf<int>(1); }
    In x6; // expected-error {{unknown type name 'In'}}
    typename A::In x7;
    using A::f;
    using A::m;
    using typename A::ty;
    int h1() { return m + f(); }
    ty x8;
    int h2(X::A &a) { return a.m + a.f(); }
  };
  struct C : D {
    int k() { return m; } // expected-error {{use of undeclared identifier 'm'}}
    int k2() { return this->m; }
    A inside;
    X::A inside2;
    D *d;
  };
  int mx;
  typedef int tx;
  static int sx();
};
struct N {
  struct A {
    int m;
    typedef int ty;
  };
  struct D : A {
    int g() { return m; }
    ty x;
  };
};
template <class T> int ff(T t) {
  struct A {
    int m;
    typedef int ty;
  };
  struct D : A {
    int g() { return m; } // expected-error {{use of undeclared identifier 'm'}}
    int h() { return this->m; }
    ty x; // expected-error {{unknown type name 'ty'}}
    typename A::ty y;
  };
  D d;
  d.m = 1;
  d.h();
  return d.m;
}
template <> struct X<char> {
  struct A {
    int m;
  };
  struct D : A {
    int g() { return m; }
  };
};
template <class T> struct Y {
  struct A {
    int m;
  };
  struct D;
};
template <class T> struct Y<T>::D : A {
  int g() { return m; } // expected-error {{use of undeclared identifier 'm'}}
  int h() { return this->m; }
};
template <class T> struct Z {
  struct A {
    int m;
  };
  struct D : A {
    int g();
    int h();
  };
};
template <class T> int Z<T>::D::g() { return m; } // expected-error {{use of undeclared identifier 'm'}}
template <class T> int Z<T>::D::h() { return this->m; }
// Valid ones, with instances.
template <class T> struct ValidX {
  struct A {
    int m;
    static int s;
    typedef int ty;
    int f() { return m; }
    int f2() { return 3; }
    template <class U> struct Tm {
      U u;
    };
    template <class U> static int tf(U u) { return u; }
    enum E { e1 = 5 };
    struct In {
      int n;
    };
  };
  struct D : A {
    int g1() { return this->m + A::m + D::m; }
    int g4() { return this->f() + A::f() + D::f2(); }
    int g6() { return A::s + A::e1 + D::s; }
    typename A::ty x2;
    typename D::ty x3;
    typename A::template Tm<int> x5;
    int g7(T t) { return A::tf(t); }
    int g9() { return A::template tf<int>(1) + this->template tf<int>(1); }
    typename A::In x7;
    using A::f;
    using A::m;
    using typename A::ty;
    int h1() { return m + f(); }
    ty x8;
    int h2(ValidX::A &a) { return a.m + a.f(); }
    A inside;
  };
  struct C : D {
    int k2() { return this->m + this->x3 + this->h1(); }
    typename ValidX::A inside2;
    D *d;
    int k3() { return D::x3 + D::m; }
  };
};
template <class T> int ValidX<T>::A::s = 4;
template <class T> int Validff(T t) {
  struct A {
    int m;
    typedef int ty;
  };
  struct D : A {
    int h() { return this->m + m; } // expected-error {{use of undeclared identifier 'm'}}
    typename A::ty y;
  };
  D d;
  d.m = t;
  d.y = 2;
  return d.m + d.h();
}
template <> struct ValidX<char> {
  struct A {
    int m;
  };
  struct D : A {
    int g() { return m; }
  };
};
template <class T> struct ValidY {
  struct A {
    int m;
  };
  struct D;
};
template <class T> struct ValidY<T>::D : A {
  int h() { return this->m; }
};
template <class T> struct ValidZ {
  struct A {
    int m;
  };
  struct D : A {
    int h();
  };
};
template <class T> int ValidZ<T>::D::h() { return this->m; }
template <class T> struct W {
  int m;
  static int n;
  struct B;
  struct F {
    static int fs;
    struct G;
  };
};
template <class T> struct W<T>::B : W {
  int k() { return this->m + m; }
  int k2() { return n; }
};
template <class T> int W<T>::n = 9;
template <class T> struct W<T>::F::G : F {
  int k() { return fs; }
};
template <class T> int W<T>::F::fs = 11;
template <class T> struct R {
  struct N;
  template <class U> struct M;
};
template <class T> struct R<T>::N {
  int a;
};
template <class T> template <class U> struct R<T>::M : N {
  int k() { return this->a; }
};
template <class T> struct Rec {
  struct I {
    struct J {
      int j;
    };
    struct K : J {
      int k() { return this->j; }
    };
  };
};
int use() {
  ValidX<int>::D d{};
  ValidX<int>::A a{};
  ValidX<int>::C c{};
  ValidX<char>::D e{};
  ValidY<int>::D y{};
  ValidZ<int>::D z{};
  W<int>::B b{};
  W<int>::F::G g;
  R<int>::M<char> r{};
  Rec<int>::I::K k{};
  return d.g1() + d.g4() + d.g6() + d.g7(1) + d.g9() + d.h1() + d.h2(a) + c.k2() + c.k3() + Validff(1) + e.g() + y.h() +
         z.h() + b.k() + b.k2() + g.k() + r.k() + k.k();
}
