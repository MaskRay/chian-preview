// RUN: %S/Inputs/verify.py %s -std=c++20
// The class in which a member function is found decides about the access to it, even if nothing names the class.
struct A {
  static int f(int);
  static int o(int), o(char);
  template <class T> static int t(T);
  static int v;

protected:
  static int s();
};
struct B : private A {};
struct OfPrivateBase : B {
  int call() { return f(1); } // expected-error {{'f' is a private member of 'A'}}
  int convert() {
    int (*p)(int) = f; // expected-error {{'f' is a private member of 'A'}}
    return p(1);
  }
  int overloaded() { return o(1); } // expected-error 1+{{'o' is a private member of 'A'}}
  int ofTemplate() { return t(1); } // expected-error 1+{{'t' is a private member of 'A'}}
  int inLambda() {
    return [] { return f(1); }(); // expected-error {{'f' is a private member of 'A'}}
  }
  int dataInLambda() {
    return [] { return v; }(); // expected-error {{'v' is a private member of 'A'}}
  }
  struct Nested {
    int call() { return f(1); } // expected-error {{'f' is a private member of 'A'}}
  };
};
struct OfPublicBase : A {
  int call() { return f(1) + o('a') + t(1) + s(); }
  int inLambda() {
    return [] { return f(1) + s(); }();
  }
  struct Nested {
    int call() { return f(1) + s(); }
  };
};
struct Hides : B {
  int f(int);
  int call() { return f(1); }
};
struct Declares : private A {
  using A::f;
};
struct OfDeclared : Declares {
  int call() { return f(1); }
};

// [class.protected]: a pointer to a member has to be of the class itself.
class D {
protected:
  void m();
  static void s();
  void o(int);
  void o(char);
  template <class T> void t(T);
  operator int();
  friend void isFriend();
};
struct E : D {
  void ofBase() {
    auto p = &D::m; // expected-error {{'m' is a protected member of 'D'}}
    void (D::*q)(int) = &D::o; // expected-error {{'o' is a protected member of 'D'}}
    auto r = &D::t<int>; // expected-error {{'t' is a protected member of 'D'}}
    auto c = &D::operator int; // expected-error {{'operator int' is a protected member of 'D'}}
  }
  void ofItself() {
    auto p = &E::m;
    auto s = &D::s;
    void (D::*q)(int) = &E::o;
    auto r = &E::t<int>;
    auto l = [] { return &E::m; };
    D::m();
  }
};
void isFriend() { auto p = &D::m; }

// A member of an anonymous union has the access of the union.
class U {
  union {
    int a;
    struct {
      int b;
    };
  };
  friend int ofFriend(U);

public:
  int own() { return a + this->b; }
  union {
    int c;
  };

protected:
  union {
    int d;
  };
};
int ofFriend(U u) { return u.a + u.b; }
struct V : U {
  using U::d;
  int get() { return d + this->d; }
  int other(U u) { return u.d; } // expected-error {{'d' is a protected member of 'U'}}
  int hidden() { return b; }     // expected-error {{'b' is a private member of 'U'}}
};
int a = U().a; // expected-error {{'a' is a private member of 'U'}}
int b = U().b; // expected-error {{'b' is a private member of 'U'}}
int c = U().c + V().d;
int U::*p = &U::a; // expected-error {{'a' is a private member of 'U'}}
template <class T> concept HasA = requires(T t) { t.a; };
static_assert(!HasA<U>);
