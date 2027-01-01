// When objects end, and variables in conditions, against clang.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct T { const char *n; T(const char *n) : n(n) { printf("+%s\n", n); } T(const T &o) : n(o.n) { printf("c%s\n", n); } ~T() { printf("-%s\n", n); } bool ok() const { return true; } int v() const { return n[0]; } explicit operator bool() const { return n[0] != 0; } };
int f(int k) { T a("a"); if (k == 0) return 1; { T b("b"); if (k == 1) return b.v(); } T c("c"); while (T("w").ok()) { T d("d"); if (k == 2) break; if (k == 3) goto out; k--; } return c.v() + T("r").v(); out: return 9; }
int two(const T &x, const T &y) { return x.v() - y.v(); }
T pick(bool b) { if (b) return T("p"); T q("q"); return q; }
T cond(bool b, T x) { return b ? x : T("else"); }
struct W { T a, b; int i; W() : b("wb"), a("wa"), i(two(T("t1"), T("t2"))) { printf("W\n"); } ~W() { printf("~W\n"); } };
struct V { T t = "init"; T u{"braces"}; };
int sw(int k) { switch (T s("s"); k) { case 1: { T a("1"); break; } case 2: return 2; default: ; } return 0; }
int conds(int n) { int r = 0; while (int m = n--) { if (m == 2) continue; r += m; } for (int i = 5; T t = "loop"; --i) if (i < 4) break; if (int z = r) return z; else return -z; }
struct Value {
  int v;
  Value(int v) : v(v) { printf("+%d ", v); }
  Value(const Value &o) : v(o.v + 10) { printf("copy%d ", v); }
  ~Value() { printf("-%d ", v); }
};
// The temporaries of a default member initializer end with it, not with the constructor.
template <class F> struct Callback {
  F f;
  T t;
};
template <class F> Callback<F> callback(F f) { return {f, "callback"}; }
struct Option {
  template <class... A> explicit Option(const A &...a) { printf("option %d\n", int(sizeof...(a))); }
  ~Option() { printf("~option\n"); }
};
struct Options {
  bool on = false;
  Option a{T("a1"), T("a2")}, b{callback([&](bool v) { on = v; })};
  Option c = Option(T("c1"));
  Options() { printf("options\n"); }
};
// Those of an aggregate end with the full expression around it.
struct Aggregate {
  T t = "t";
  const char *n = T("n").n;
  const T &r = T("r");
};
int use(const Aggregate &a, T b) { return printf("use %s %s %s\n", a.n, a.r.n, b.n); }
void aggregates() {
  use(Aggregate{}, "b");
  Aggregate a{};
  Aggregate list[] = {{}, {"t2"}};
  printf("%s %s\n", a.r.n, list[1].r.n);
}
void statementExpressions(bool b) {
  Value a = ({ Value x(1); Value y(2); x; });
  const Value &r = ({ b ? Value(3) : Value(4); });
  printf("%d %d\n", a.v, r.v);
}

// Those of default arguments for a base or member without an initializer end before the next one begins.
struct Default {
  Default(const T &t = "default") { printf("Default\n"); }
  Default(const Default &, const T &t = "copy") { printf("Default copy\n"); }
};
struct Implicit : Default {
  Default a, b[2];
  Implicit(int) { printf("Implicit\n"); }
};
struct Virtual : virtual Default {
  Virtual() { printf("Virtual\n"); }
};
void implicitInitializers() {
  Implicit i(1), j = i;
  Virtual v;
}
int main() {
  implicitInitializers();
  printf("%d\n", conds(4)); if (int y = 0; T("cond").v() > y) printf("init\n"); if (T t{"decl"}; !t.ok()) ; else printf("else\n");

  for (int k = 0; k < 6; ++k) printf("f %d\n", f(k));
  int x = two("x", "y") + two(T("z"), "u"); printf("%d\n", x);
  T p = pick(true), q = pick(false);
  T r = cond(true, p); T s = cond(false, q);
  bool b = x > 100 && T("no").ok(); b = b || T("yes").ok();
  T("comma"), printf("between\n");
  { W w; } { V v; V v2 = v; }
  const T &ext = T("ext"); const T &ext2 = "ext2"; printf("%s %s\n", ext.n, ext2.n);
  for (T it("it"); x < 9000; x += 9000) printf("body\n");
  (void)T("void");
  T arr[] = {"e0", T("e1"), p};
  printf("size %d\n", int(sizeof arr / sizeof *arr));
  statementExpressions(true);
  aggregates();
  Options options;
}
