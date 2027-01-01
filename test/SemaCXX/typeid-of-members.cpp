// RUN: %S/Inputs/verify.py %s -std=c++20
// Members, parameters and local variables in the operand of typeid, which is only evaluated for a polymorphic class
namespace std { class type_info; }
struct Poly { virtual ~Poly(); };
struct S { int m; };
const std::type_info& k = typeid(S::m);
const std::type_info& n = typeid(*(Poly*)(0*sizeof S::m));
typedef void Const() const;
void ofTypes(int n) {
  typeid(Const); // expected-error {{of 'typeid' cannot have}}
  typeid(Const S::*);
  typeid(char[n]); // expected-error {{'typeid' of variably modified type}}
}
void defaults(int n, const Poly &p, Poly q, const std::type_info &a = typeid(n),
              const std::type_info &b = typeid(p), // expected-error {{default argument references parameter 'p'}}
              const std::type_info &c = typeid(q)); // expected-error {{default argument references parameter 'q'}}
struct Members {
  S s;
  Poly p;
  static const std::type_info &f() { return typeid(s); }
  static const std::type_info &g() { return typeid(p); } // expected-error {{invalid use of}}
};
void local(int n, Poly &p) {
  struct Local {
    const std::type_info &f() { return typeid(n); }
    const std::type_info &g() { return typeid(p); } // expected-error {{reference to local variable 'p' declared in enclosing function}}
  };
  auto a = [=] { return &typeid(n); };
  static_assert(sizeof(a) == 1);
  auto b = [&] { return &typeid(p); };
  static_assert(sizeof(b) == sizeof(&p));
  [] { return &typeid(n); }();
  [] { return &typeid(p); }(); // expected-error {{cannot be implicitly captured in a lambda with no capture-default specified}}
}
template <class T> const std::type_info &dependent(T &t, const std::type_info &a = typeid(t)) {
  return *[] { return &typeid(t); }(); // expected-error {{cannot be implicitly captured in a lambda with no capture-default specified}}
}
int i;
const std::type_info &e = dependent(i), &h = dependent(*(Poly *)0, e);
