// RUN: %S/Inputs/verify.py %s -std=c++20 -Wno-everything -Wreturn-type -Wuninitialized -Wimplicit-fallthrough -Werror
// Warnings that need the ways that control takes through a body.
// Pragmas for other warnings do not matter.
#pragma GCC diagnostic ignored "-Wpedantic"
#include <new>
#include <typeinfo>
enum E { Red, Green, Blue };
struct B { virtual int g(); int h(); [[noreturn]] void dies(); [[noreturn]] virtual void vdies(); };
struct S { S(); S(int); ~S(); int x; operator int() const; };
struct D { ~D() noexcept(false); };
struct N { [[noreturn]] N(); [[noreturn]] N(int); };
struct Dead { [[noreturn]] ~Dead(); };
[[noreturn]] void die(int = 0); [[noreturn]] bool no(); void use(int); void ref(int &); int cond();
template <class T> [[noreturn]] void tdie(T);
int a1(B *b) { b->g(); } // expected-error {{non-void function does not return a value}}
int a2() { (void)typeid(int); } // expected-error {{non-void function does not return a value}}
int a3(B *b) { (void)typeid(*b); } // expected-error {{non-void function does not return a value}}
int a4(int k) { S s; if (k) return 1; }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int a6() { throw 1; }
int a7(int k) { if (k) throw S(); else return 1; }
int a8(int k) { if (k) throw 1; } // expected-error {{non-void function does not return a value in all control paths}}
int a9(int k) { return k ? 1 : throw 2; }
int b1(int k) { k ? (void)0 : throw 2; }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int b2(int k) { k ? throw 1 : throw 2; }
int b4(B *b) { b->dies(); }
int b5(B *b) { b->vdies(); }
int b6() { tdie(1); }
int b7() { N n; }
int b8() { N(1); }
int b9() { Dead d; }
int c1() { Dead(); }
int c2(int k) { try { return k; } catch (int) { return 1; } }
int c3(int k) { try { return k; } catch (int) { } }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int c4(int k) { try { die(); } catch (...) { return 1; } }
int c5(int k) { try { die(); } catch (...) { throw; } }
int c6(int k) { try { k++; } catch (...) { return 1; } }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int c7(int k) try { return k; } catch (...) { }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int c8(int *p) { new (p) int(3); } // expected-error {{non-void function does not return a value}}
int c9(int *p) { delete p; } // expected-error {{non-void function does not return a value}}
int d1() { auto l = [] { return 1; }; l(); } // expected-error {{non-void function does not return a value}}
int d2() { auto l = [](int k) -> int { if (k) return 1; }; return l(1); }
// expected-error@-1 {{non-void lambda does not return a value in all control paths}}
int d3(int k) { for (;;) { if (k) break; } } // expected-error {{non-void function does not return a value}}
int d4(int k) { while (true) { S s; } }
int d5(int (&a)[3]) { for (int i : a) return i; }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int d6(const S &s) { switch (s) { case 1: return 1; default: die(); } }
int d7() { die(); S s; }
int d8(int (B::*m)(), B b) { (b.*m)(); } // expected-error {{non-void function does not return a value}}
template <class T> int e1(T t) { if (t) return 1; }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
template <class T> int e2(T t) { if constexpr (sizeof(T) == 4) return 1; }
// expected-error@-1 {{non-void function does not return a value}}
int e3() { return e1(1) + e2(1) + e2('a'); }
template <class T> T e4() { } // expected-error {{non-void function does not return a value}}
void e5() { e4<void>(); e4<int>(); }
int e6(int k) { if constexpr (sizeof(int) == 4) return k; }
struct M { int f() { } int x = 1; M() { } ~M() { } operator int() { } M &operator=(const M &) { } };
// expected-error@-1 3 {{non-void function does not return a value}}
int main() { }
constexpr int e7(int k) { if (k) return 1; }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int e9(int k) { static S s(k); } // expected-error {{non-void function does not return a value}}
int f2(int k) { do { if (k) continue; return 1; } while (0); }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int f3(int k) { S s; { S t; goto out; } out: ; } // expected-error {{non-void function does not return a value}}
int f4() { new N; }
int f5() { S s[2]; S t = S(1), *u = new S[3]{1, 2}; } // expected-error {{non-void function does not return a value}}
int f6(int k) { if (S s; k) return 1; else return 2; }
int f7(int k) { __builtin_unreachable(); }
int f8(int k) { [[maybe_unused]] auto [p, q] = (const int (&)[2])k; }
// expected-error@-1 {{non-void function does not return a value}}
int f9(int k) { while (k) { S s; if (k == 1) return 1; } }
// expected-error@-1 {{non-void function does not return a value in all control paths}}

namespace constants {
int a1() { false || no(); }
int a2() { true && no(); }
int a3() { true || no(); } // expected-error {{non-void function does not return a value}}
int a4() { switch (sizeof(int)) { case 4: return 1; case 8: break; } }
int a5() { switch (sizeof(int)) { case 2: return 1; case 8: return 2; } }
// expected-error@-1 {{non-void function does not return a value}}
int a6() { switch (sizeof(int)) { case 2: return 1; default: return 2; } }
int a7() { switch (sizeof(int)) { case 1 ... 4: die(); } }
int a0() { switch (0) { case -5 ... 5: return 1; } }
int a8(E e) { switch (e) { case Red: return 1; case Green: case Blue: return 2; } }
int a9(E e) { switch (e) { case Red: return 1; case Green: return 2; } }
// expected-error@-1 {{non-void function does not return a value in all control paths}}
int b1(E e) { switch (e) { case Red: return 1; default: return 2; } }
int b4(int k) try { return k; }
catch (...) {
  use(1);
} // expected-error {{non-void function does not return a value in all control paths}}
}

namespace variables {
int a1() { int x; return x; } // expected-error {{variable 'x' is uninitialized when used here}}
int a2() { int x; ref(x); return x; }
int a4() { int x; auto l = [&] { x = 1; }; l(); return x; }
int a5() { int x; auto l = [x] { return x; }; return l(); }
// expected-error@-1 {{variable 'x' is uninitialized when used here}}
int a6() { int x; auto l = [&x] { return x; }; return l(); }
int a7() { int x; int &r = x; r = 1; return x; }
int a8() { int x; S s(x); return 0; } // expected-error {{variable 'x' is uninitialized when used here}}
int a9() { int x; try { x = cond(); } catch (...) { return 0; } return x; }
int b1() { int x; for (int i = 0; i < 3; ++i) { if (i) use(x); x = i; } return 0; }
int b2() { int *p; delete p; return 0; } // expected-error {{variable 'p' is uninitialized when used here}}
int b3() { int *p; *p = 1; return 0; } // expected-error {{variable 'p' is uninitialized when used here}}
int b4() { S *p; return p->x; } // expected-error {{variable 'p' is uninitialized when used here}}
int b5() { int x; return sizeof(x); }
int b6() { int x; decltype(x) y = 1; return y; }
int b7(int k) { switch (k) { case 1: use(1); case 2: use(2); [[fallthrough]]; case 3: use(3); break; case 4: throw 1; default: return 1; } return 0; }
// expected-error@-1 {{unannotated fall-through between switch labels}}
int b7a(int k) { switch (k) { case 1: use(1); [[__fallthrough__]]; case 2: use(2); [[__gnu__::__fallthrough__]]; case 3: use(3); __attribute__((__fallthrough__)); case 4: return 4; } return 0; }
int b7b(int k) { switch (k) { case 1: if (k > 0) { [[fallthrough]]; } else { return 1; } case 2: return 2; } return 0; }
// The jump in the step of a "for" is never made if the step is never reached, as in scoped_cond_guard() of Linux.
int b7c(int k) { for (;; ({ goto done; })) if (!k) { return -1; done: break; } else return k; }
// One operand of "&&" or "||" can decide a condition.
int b7e(int k) { if (k && false) return k; else return 1; }
int b7f(int k) { while (cond() || true) return k; }
int b7d(int k) { if (k > 5) goto other; switch (k) { case 1: return 1; other: case 2: k++; label: again: case 3: return k; } return 0; }
int b8() { int x; throw x; } // expected-error {{variable 'x' is uninitialized when used here}}
int b9() { int x; new int(x); return 0; } // expected-error {{variable 'x' is uninitialized when used here}}
int c1() { int x; if (int y = cond()) x = y; else throw 1; return x; }
template <class T> T c2() { T x; return x; } int c3() { return c2<int>(); }
// expected-error@-1 {{variable 'x' is uninitialized when used here}}
int c4() { int x; static int y = x; return y; } // expected-error {{variable 'x' is uninitialized when used here}}
int c6() { int x; (void)x; return 0; }
int c7() { int x; const int &r = x; return r; }
int c8() { bool b; return b ? 1 : 0; } // expected-error {{variable 'b' is uninitialized when used here}}
int c9() { double d; return d < 1; } // expected-error {{variable 'd' is uninitialized when used here}}
struct Agg { int a; }; int d1() { Agg a; return a.a; }
int e2() { decltype(nullptr) p; void *q = p; return !q; }
int e3() { int (*pf)(int); return (pf = [](int x) { return x; })(pf != nullptr); }
}
