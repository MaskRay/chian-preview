// RUN: %S/Inputs/verify.py %s -std=c++17
// RUN: %S/Inputs/verify.py %s -std=c++17 -fnew-frontend
// Names in classes of templates that depend on the base
template <class T> struct X {
  struct A {
    int m;
    static int s;
    typedef int ty;
    int f();
  };
  struct D : A {
    int g() { return m; } // expected-error {{use of undeclared identifier 'm}}
    ty x; // expected-error {{unknown type name 'ty}}
  };
};
template <class T> void ff() {
  struct A {
    int m;
    typedef int ty;
  };
  struct D : A {
    int g() { return m; } // expected-error {{use of undeclared identifier 'm}}
    ty x; // expected-error {{unknown type name 'ty}}
  };
}
template <class T> struct Y {
  struct B {
    struct C {};
  };
  struct D : B {
    C c; // expected-error {{unknown type name 'C}}
  };
};
int main() {
  X<int>::D().g();
  ff<int>();
  Y<int>::D d;
}
