// Declarations of members, their lookup and their symbols, against clang.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
namespace ns {
class C {
  int v;
public:
  C(int v = 0);
  C(const C &);
  ~C();
  C &operator=(const C &);
  int value() const &;
  int value() &&;
  C operator+(const C &) const;
  static C zero();
  static const int limit = 10;
  static int table[3];
  typedef unsigned Size;
  Size size(Size a, int (*cb)(C *, const C &));
  enum Kind { One = 1, Two }; enum class Sc : char { X, Y };
  Kind kind() const; Sc sc(Sc) const;
  struct Nested;
  operator int() const; operator const char *() const;
  bool operator<(const C &) const; C &operator<<(int); C &operator<<(const char *);
  C *operator&(); void operator()(); void operator()(int, ...);
  const C &self() const { return *this; } C &self() { return *this; }
  friend int peek(const C &c) { return c.v; }
};
struct C::Nested { C c; Nested(const C &c); C get() const; static int n; };
C::C(int v) : v(v) {}
C::C(const C &o) : v(o.v) {}
C::~C() {}
C &C::operator=(const C &o) { v = o.v; return *this; }
int C::value() const & { return v; }
int C::value() && { return -v; }
C C::operator+(const C &o) const { return C(v + o.v); }
C C::zero() { return C(); }
const int C::limit;
int C::table[3] = {1, 2, limit};
C::Size C::size(Size a, int (*cb)(C *, const C &)) { return a + cb(this, *this); }
C::Kind C::kind() const { return Two; }
C::Sc C::sc(Sc s) const { return s == Sc::X ? Sc::Y : Sc::X; }
C::Nested::Nested(const C &c) : c(c) { ++n; }
C C::Nested::get() const { return c + C(1); }
int C::Nested::n = 3;
C::operator int() const { return v; }
C::operator const char *() const { return "str"; }
bool C::operator<(const C &o) const { return v < o.v; }
C &C::operator<<(int i) { v = v * 10 + i; return *this; }
C &C::operator<<(const char *s) { while (*s) ++v, ++s; return *this; }
C *C::operator&() { return this; }
void C::operator()() { printf("call\n"); }
void C::operator()(int n, ...) { printf("call %d\n", n); }
} // namespace ns
using ns::C;
int cb(C *p, const C &r) { return p->value() + r.value(); }
struct Fwd; Fwd *id(Fwd *f) { return f; }
struct Fwd { int a; struct { int b, c; }; union { int d; float e; }; int get() { return a + b + c + d; } };
struct Bits { unsigned a : 3; int b : 5; int sum() const { return a + b; } Bits(int x) : a(x), b(-x) {} };
struct Chain { int v; Chain &add(int n) { v += n; return *this; } Chain twice() const { return {v * 2}; } };
struct Rec { Rec *next; int v; Rec(int v, Rec *n = nullptr) : next(n), v(v) {} int sum() const { return v + (next ? next->sum() : 0); } };
int over(const C &) { return 1; } int over(C &&) { return 2; } int over(int) { return 3; }
struct D1 { int v; D1(int v) : v(v) {} explicit D1(const char *) : v(-1) {} }; struct D2 { D2(double) {} };
int which(D1) { return 1; } int which(D2, int) { return 2; }
static int sfree(const D1 &a, const D1 &b) { return a.v * b.v; }
struct Ref { int &r; const int c; Ref(int &x) : r(x), c(x) {} void inc() const { ++r; } };
inline int counter = 5; 
struct K { static constexpr int N = 8; static inline int m = 4; int a[N]; };
int main() {
  C a(3), b = a + C(4); 
  printf("%d %d %d\n", a.value(), C(5).value(), b.value());
  printf("%d %u\n", C::table[2], a.size(2, cb));
  printf("%d %d %d\n", a.kind(), int(a.sc(C::Sc::X)), C::Two);
  C::Nested n(b); printf("%d %d\n", n.get().value(), C::Nested::n);
  int i = a; const char *s = a; printf("%d %s %d\n", i, s, a < b);
  a << 4 << "abc"; printf("%d %d\n", int(a), peek(a)); (&a)->operator()(); a(1, 2, 3.0);
  Fwd f = {1, {2, 3}, {4}}; printf("%d\n", id(&f)->get());
  Bits bits(3); printf("%d\n", bits.sum());
  Chain c = {1}; c.add(2).add(3); printf("%d %d\n", c.v, c.twice().add(1).v);
  Rec r1(1), r2(2, &r1); printf("%d\n", r2.sum());
  const C cc(9); printf("%d %d %d\n", over(a), over(C()), over(cc.self()));
  printf("%d %d %d\n", which(3), which(3, 4), sfree(3, 4));
  int x = 6; Ref ref(x); ref.inc(); ref.r += 1; printf("%d %d\n", x, ref.c);
  printf("%d %d %d\n", counter, K::N + K::m, int(sizeof(K)));
  C *pc = new C[2]{}; delete[] pc;
  void *raw = operator new(8); operator delete(raw);
  a.~C();
  int num = 3; num.~decltype(num)();
}
