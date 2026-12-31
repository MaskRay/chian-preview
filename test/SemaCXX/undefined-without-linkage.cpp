// RUN: %S/Inputs/verify.py %s -std=c++17
// What is used needs a definition if no other file can have it
namespace {
struct L {
  int x;
};
void nf();
extern int nv;
struct M {
  void mf();
  static int sm;
  template <class T> void tm();
};
} // namespace
extern L ext_l; // expected-error {{variable 'ext_l' is used but not defined in this translation unit, and cannot be defined in any other translation unit because its type does not have linkage}}
L ext_f(); // expected-error {{function 'ext_f' is used but not defined in this translation unit, and cannot be defined in any other translation unit because its type does not have linkage}}
L def_f();
L def_f() { return {}; }
extern L def_l;
L def_l;
L never();
int u2 = ext_f().x + def_f().x + def_l.x + ext_l.x;
int u3 = sizeof(never());
typedef struct {
  int a;
} const NL;
extern NL nl1(); // expected-error {{function 'nl1' is used but not defined in this translation unit, and cannot be defined in any other translation unit because its type does not have linkage}}
int u4 = nl1().a;
typedef struct {
  int a;
} NM;
extern NM nm1();
int u6 = nm1().a;
auto lam = [] {};
typedef decltype(lam) LT;
LT lf(); // expected-error {{function 'lf' is used but not defined in this translation unit, and cannot be defined in any other translation unit because its type does not have linkage}}
void u7() { lf(); }
template <class T> struct W {};
W<LT> wf();
void u8() { wf(); }
void wp(LT *); // expected-error {{function 'wp' is used but not defined in this translation unit, and cannot be defined in any other translation unit because its type does not have linkage}}
void u9() { wp(&lam); }
struct {
  template <class T> void operator()(T);
  struct {
    void f(LT);
  } inner;
} unnamed; // Clang does not ask for the members of what has no name itself
struct {
  void f(LT); // expected-error {{is used but not defined in this translation unit}}
} typedef Named;
void u13() {
  unnamed(lam);
  unnamed.inner.f(lam);
  Named().f(lam);
}
inline auto il = [] {};
decltype(il) itf();
void u10() { itf(); }
int u12() {
  M().mf();
  M().tm<int>();
  nf();
  return nv + M::sm;
}
extern "C" L cl();
int u15() { return cl().x; }
struct HL {
  L m;
  void mf();
};
void u16(HL h) { h.mf(); }
namespace std {
template <class T> T &&move(T &);
}
void u17() {
  struct S {
  } s;
  std::move(s);
}
