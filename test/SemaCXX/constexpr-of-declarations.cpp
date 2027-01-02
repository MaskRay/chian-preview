// Which declarations have to say constexpr, and what a function defaulted behind its class is.
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace constexpr_again {
template <class T> struct A { ~A(); constexpr A(); A(int); };
struct FC { friend constexpr A<int>::A(int); friend A<int>::A(); friend constexpr A<int>::~A(); }; // expected-error {{constexpr declaration of 'A' follows non-constexpr declaration}} // expected-error {{constexpr declaration of '~A' follows non-constexpr declaration}} // expected-error {{non-constexpr declaration of 'A' follows constexpr declaration}}
struct VC { VC(); constexpr VC(int); int f(); constexpr int g() const; static int s(); template<class T> void t(); template<class T> constexpr void t2(); };
struct FD { friend constexpr VC::VC(); friend VC::VC(int); // expected-error {{constexpr declaration of 'VC' follows non-constexpr declaration}} // expected-error {{non-constexpr declaration of 'VC' follows constexpr declaration}}
 friend constexpr int VC::f(); friend int VC::g() const; friend consteval int VC::s(); // expected-error {{consteval declaration of 's' follows non-constexpr declaration}} // expected-error {{constexpr declaration of 'f' follows non-constexpr declaration}} // expected-error {{non-constexpr declaration of 'g' follows constexpr declaration}}
};
constexpr int gg(); int hh();
struct FE {
 friend int gg(); // expected-error {{non-constexpr declaration of 'gg' follows constexpr declaration}}
 friend constexpr int hh(); }; // expected-error {{constexpr declaration of 'hh' follows non-constexpr declaration}}
template <class T> int t1();
template <class T> constexpr int t1(); // expected-error {{constexpr declaration of 't1' follows non-constexpr declaration}}
template <class T> constexpr int t2();
template <class T> int t2(); // expected-error {{non-constexpr declaration of 't2' follows constexpr declaration}}
template <> constexpr int t1<int>() { return 1; }
template <> int t2<int>() { return 1; }
template <class T> consteval int t3();
template <class T> constexpr int t3() { return 1; } // expected-error {{constexpr declaration of 't3' follows consteval declaration}}
template <class T> struct M { template <class U> void f(); template <class U> constexpr void g(); };
template <class T> template <class U> constexpr void M<T>::f() {} // expected-error {{constexpr declaration of 'f' follows non-constexpr declaration}}
template <class T> template <class U> void M<T>::g() {} // expected-error {{non-constexpr declaration of 'g' follows constexpr declaration}}
auto operator+(VC, auto);
constexpr auto operator+(VC, auto) { return 1; } // expected-error {{constexpr declaration of 'operator+' follows non-constexpr declaration}}
}
namespace again {
struct B { constexpr ~B(); ~B() = default; }; // expected-error {{destructor cannot be redeclared}}
struct B1 { ~B1(); ~B1(); }; // expected-error {{destructor cannot be redeclared}}
struct B3 { B3(); B3(); }; // expected-error {{constructor cannot be redeclared}}
struct B4 { virtual ~B4() {} ~B4(); int x; }; // expected-error {{destructor cannot be redeclared}}
struct B5 { ~B5() = default; ~B5() = delete; }; // expected-error {{destructor cannot be redeclared}}
struct B6 { ~B6() noexcept; ~B6(); }; // expected-error {{destructor cannot be redeclared}}
struct B7 { operator int(); operator int(); }; // expected-error {{conversion function cannot be redeclared}}
template <class T> struct B8 { ~B8(); ~B8() requires (sizeof(T) > 1); };
struct NC { constexpr NC() = default; NC(const NC &); constexpr NC(NC &&) = default; int n = 42; };
NC::NC(const NC &) = default;
constexpr NC nc1 = NC(NC());
constexpr NC nc2 = nc1; // expected-error {{constexpr variable 'nc2' must be initialized by a constant expression}}
struct ND { constexpr ND() = default; ND(const ND &) = default; int n = 42; };
constexpr ND nd1; constexpr ND nd2 = nd1;
struct NE { constexpr NE(int); NE(); ~NE(); };
NE::~NE() = default;
constexpr NE::NE(int) {}
constexpr NE ne(1); // expected-error {{constexpr variable}}
}
namespace defaulted_later {
struct X { constexpr X() {} ~X() {} };
constexpr X x; // expected-error {{constexpr variable}}
struct Y { constexpr Y() {} constexpr ~Y() {} };
constexpr Y y;
struct Z { constexpr Z() {} ~Z(); };
Z::~Z() = default;
constexpr Z z; // expected-error {{constexpr variable}}
struct W { X x; constexpr W() {} };
constexpr W w; // expected-error {{constexpr variable}}
struct V { constexpr V() = default; V(const V &); V &operator=(const V &); int n = 1; };
inline V::V(const V &) = default;
inline V &V::operator=(const V &) = default;
constexpr V v1; constexpr V v2 = v1; constexpr V v3{v1}; // expected-error {{constexpr variable 'v2' must be initialized by a constant expression}} // expected-error {{constexpr variable 'v3' must be initialized by a constant expression}}
constexpr int k() { V a, b; a = b; return a.n; }
constexpr int k1 = k(); // expected-error {{constexpr variable 'k1' must be initialized by a constant expression}}
struct U { V v; };
constexpr U u1; constexpr U u2 = u1; // expected-error {{constexpr variable 'u2' must be initialized by a constant expression}}
}

consteval void t1();
void t2();
constexpr int t3(int);
void t4() {
  void t1(); // expected-error {{non-constexpr declaration of 't1' follows consteval declaration}}
  consteval void t2(); // expected-error {{consteval declaration of 't2' follows non-constexpr declaration}}
  constexpr int t3(int);
}

extern constexpr int ec1; // expected-error {{constexpr variable declaration must be a definition}}
extern constexpr int ec2 = 1;
extern "C" constexpr int ec3; // expected-error {{constexpr variable declaration must be a definition}}
template <class T> extern constexpr T ec4; // expected-error {{constexpr variable declaration must be a definition}}
void ec5() { extern constexpr int x; } // expected-error {{constexpr variable declaration must be a definition}}

namespace literal_types {
struct NL { ~NL(); };
constexpr NL decl_only();
constexpr NL deleted() = delete;
constexpr void ok_void() {}
constexpr NL &ok_ref(NL &x) { return x; }
constexpr NL *ok_ptr(NL *x) { return x; }
constexpr NL bad_ret() { return {}; } // expected-error {{constexpr function's return type}}
constexpr auto bad_deduced() { return NL{}; } // expected-error {{constexpr function's return type}}
constexpr int bad_param(NL) { return 0; } // expected-error {{constexpr function's 1st parameter type}}
consteval NL bad_ce_ret() { return {}; } // expected-error {{consteval function's return type}}
consteval int bad_ce_param(int, NL) { return 0; } // expected-error {{consteval function's 2nd parameter type}}
struct S {
  ~S();
  constexpr int ok_mem() { return 1; }
  constexpr S(NL) {} // expected-error {{constexpr constructor's 1st parameter type}}
};
template <class T> constexpr T dep(T x) { return x; }
void use_dep() { (void)dep(NL{}); }
} // namespace literal_types
// The attribute is the same as constinit, also at another declaration.
namespace require_constant_initialization {
#define CONSTANT [[clang::require_constant_initialization]]
int f();
struct Literal { int v; constexpr Literal(int i) : v(i) {} ~Literal(); };
CONSTANT int a, b = 1;
CONSTANT Literal c(1);
CONSTANT thread_local int d = f(); // expected-error {{variable does not have a constant initializer}}
CONSTANT extern int e;
int e = f(); // expected-error {{variable does not have a constant initializer}}
struct S { CONSTANT static int v; };
int S::v = f(); // expected-error {{variable does not have a constant initializer}}
int g() { CONSTANT static int good = 1, bad = f(); return good + bad; } // expected-error {{variable does not have a constant initializer}}
int i = f(), j [[clang::require_constant_initialization]] = 2;
}
// `constinit` at another declaration.
int run_time();
extern constinit int declared;
int declared = run_time(); // expected-error {{variable does not have a constant initializer}}
struct Static { static constinit int good, bad; };
int Static::good = 3;
int Static::bad = run_time(); // expected-error {{variable does not have a constant initializer}}
