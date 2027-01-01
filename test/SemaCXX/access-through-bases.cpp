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

// A using-declaration names a member through the class in front of "::".
namespace using_declarations {
struct A { int m; void f(); void f(int); using type = int; };
struct B : private A { using A::f; };
struct C : B {
  using B::f;
  using B::m; // expected-error {{'m' is a private member of 'using_declarations::A'}}
};
template <class T> struct D : T { using T::m; };           // expected-error {{'m' is a private member of 'using_declarations::A'}}
template <class T> struct E : T { using T::f; };           // expected-error {{'f' is a private member of 'using_declarations::Q'}}
template <class T> struct F : T { using typename T::type; }; // expected-error {{'type' is a private member of 'using_declarations::A'}}
class P { void f(); friend struct E<P>; };
class Q : P { void f(int); public: void f(long); };
struct R : private A { friend struct D<R>; };
D<B> d; // expected-note {{requested here}}
D<R> ok1;
E<B> ok2;
E<P> ok3;
E<Q> e; // expected-note {{requested here}}
F<B> f; // expected-note {{requested here}}
} // namespace using_declarations

// A using-declaration can name an enumerator of any class, also outside of classes.
namespace using_enumerators {
struct A { enum { a, b, c }; };
struct B : private A { using A::b; };
struct C : B {
  using B::a; // expected-error {{'a' is a private member of 'using_enumerators::A'}}
  using B::b;
};
class P {
  enum { p, q };
  friend void ofFriend();
  template <class T> friend void inTemplate();
};
struct D { using P::p; }; // expected-error {{'p' is a private member of 'using_enumerators::P'}}
using P::q;               // expected-error {{'q' is a private member of 'using_enumerators::P'}}
using B::b;
void ofFriend() { using P::p; }
int local() {
  using B::c; // expected-error {{'c' is a private member of 'using_enumerators::A'}}
  using B::b;
  return b;
}
template <class T> void inTemplate() { using T::p; }
template <class T> void noFriend() { using T::p; } // expected-error {{'p' is a private member of 'using_enumerators::P'}}
template void inTemplate<P>();
template void noFriend<P>(); // expected-note {{requested here}}
} // namespace using_enumerators

// In an instance, a using-declaration can name a dependent base's using-declaration.
namespace using_chains {
struct B { void f(); void g(); };
template <class T> struct Mid : B { using B::f; };
template <class T> struct Out : private Mid<T> { using Mid<T>::f; };
void test(Out<int> o) {
  o.f();
  o.g(); // expected-error {{'g' is a private member of 'using_chains::B'}}
}
} // namespace using_chains

// A friend may convert to a protected base of a base, as Boost.MultiIndex does.
namespace friends_and_bases {
struct B {};
struct Protected : protected B {};
struct Private : private B {};
struct C : Protected {
  friend struct F;
  friend B &convert(C &c);
};
struct D : Private { friend struct F; };
struct F {
  static B &c(C &c) { return c; }
  static B &d(D &d) { return d; } // expected-error {{to its private base class}}
};
B &convert(C &c) { return c; }
B &other(C &c) { return c; } // expected-error {{base class}}
} // namespace friends_and_bases

// A cast of an lvalue to an rvalue reference converts to the base, and so does the argument of a destroying delete.
namespace std {
struct destroying_delete_t {};
} // namespace std
namespace converted_objects {
struct A {
  void operator delete(A *, std::destroying_delete_t);
};
struct Public : A {};
struct C : private A {
  using A::operator delete;
  void ofMember() {
    static_cast<A &&>(*this);
    delete this;
  }
};
template <class T> concept Moves = requires(T t) { static_cast<A &&>(t); };
static_assert(Moves<Public> && !Moves<C>);
void test(C &c, Public &p) {
  static_cast<A &&>(c); // expected-error {{to its private base class}}
  (void)(A &&)c;
  static_cast<A &&>(p);
  delete &c; // expected-error {{private base class}}
  delete &p;
}
} // namespace converted_objects

// [basic.stc.dynamic.deallocation]/3: the parameters of a destroying operator delete.
namespace std {
enum class align_val_t : decltype(sizeof 0) {};
} // namespace std
namespace destroying_parameters {
using size_t = decltype(sizeof 0);
struct Other;
struct A {
  void operator delete(A *, std::destroying_delete_t, size_t, std::align_val_t);
  void operator delete(A *, std::destroying_delete_t, std::align_val_t);
  void operator delete(A *, std::destroying_delete_t, int);                      // expected-error {{can have only an optional size and optional alignment parameter}}
  void operator delete(A *, std::destroying_delete_t, std::align_val_t, size_t); // expected-error {{can have only an optional size and optional alignment parameter}}
  void operator delete(Other *, std::destroying_delete_t);                       // expected-error {{1st parameter of destroying 'operator delete' must have type}}
};
template <class T> struct B {
  void operator delete(B *, std::destroying_delete_t, size_t);
};
B<int> b;
} // namespace destroying_parameters

// A name in front of "::" is looked up in the class of the object, where it is a member with an access.
namespace qualified_members {
struct A { int i; static int s; };
using T = A;
class B : A {
  using N = T;
  friend int of_friend(B b) { return b.A::s + b.A::i; }
};
int f(B b) {
  return b.::qualified_members::A::s + b.T::s +
         b.A::s; // expected-error {{'A' is a private member of}}
}
int g(B b) { return b.N::s; } // expected-error {{'N' is a private member of}}
// The implicit "this->" has to be converted to the class in front of the name.
struct C : B {
  int g() {
    return T::s +
           T::i; // expected-error {{to its private base class}}
  }
};
} // namespace qualified_members

// An elaborated-type-specifier names the class itself, not the injected-class-name of an inaccessible base.
namespace elaborated {
struct A { int f(); };
struct B : private A {};
class C : B {
  friend struct A;
  struct A *a;
  A *b; // expected-error {{'A' is a private member of}}
  int i;
};
int A::f() { return static_cast<C *>(static_cast<void *>(this))->i; }
} // namespace elaborated

// A friend of D names a member that is public in A and protected in C.
namespace protected_base_of_base {
struct A { int a; static int s; };
struct B : A {};
struct C : protected B {};
class D : public C { friend int f(D &); };
int f(D &d) { return d.a + D::s; }
int g(D &d) { return d.a; } // expected-error {{'a' is a protected member of}}
} // namespace protected_base_of_base

// [class.paths]: the path that gives most access decides, in any order of the bases.
namespace several_paths {
struct A { int a; };
struct B : virtual A {};
struct C1 : protected B, private virtual A {};
struct C2 : private virtual A, protected B {};
struct C3 : private B, private virtual A {};
class D1 : public C1 { friend int f(D1 &); };
class D2 : public C2 { friend int f(D2 &); };
class D3 : public C3 { friend int f(D3 &); };
int f(D1 &d) { return d.a; }
int f(D2 &d) { return d.a; }
int f(D3 &d) { return d.a; } // expected-error {{'a' is a private member of}}
} // namespace several_paths

// C has two subobjects A, so c is converted to B before the call. The access still depends on the class of c.
namespace call_with_several_subobjects {
struct A { int m() const; };
struct B : A { protected: using A::m; };
struct C : A, protected B { friend int f(const C &); };
int f(const C &c) { return c.B::m(); }
struct D : private A, protected B { friend int h(const D &); };
int h(const D &d) { return d.B::m() + static_cast<const B &>(d).B::m(); } // expected-error {{'m' is a protected member of}}
} // namespace call_with_several_subobjects
