// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct Shape {
  virtual ~Shape() { printf("~Shape\n"); }
  virtual int area() const = 0;
  virtual const char *name() const { return "shape"; }
  int twice() const { return 2 * area(); }
};
struct Sq : Shape {
  int s;
  Sq(int s) : s(s) {}
  auto area() const -> int override { return s * s; }
  ~Sq() { printf("~Sq %d\n", s); }
};
struct Named {
  virtual const char *label() { return "named"; }
  long pad = 3;
  virtual ~Named() { printf("~Named\n"); }
};
struct Both : Sq, Named {
  Both() : Sq(5) {}
  auto name() const -> const char *final { return "both"; }
  const char *label() override {
    printf("label %d\n", s);
    return "both-label";
  }
  ~Both() { printf("~Both\n"); }
};
struct Key {
  virtual void f();
  virtual void g() { printf("Key::g\n"); }
  int k = 1;
};
void Key::f() { printf("Key::f %d\n", k); }
struct Ctor {
  Ctor() { who(); }
  virtual void who() { printf("Ctor\n"); }
  virtual ~Ctor() { who(); }
};
struct Ctor2 : Ctor {
  Ctor2() { who(); }
  void who() override { printf("Ctor2\n"); }
  ~Ctor2() { who(); }
};
struct Cov {
  virtual Named *self() { return 0; }
  virtual Cov &ref() { return *this; }
  virtual ~Cov() {}
};
struct Cov2 : Cov {
  Both b;
  Both *self() override { return &b; }
  Cov2 &ref() override { return *this; }
};
struct Cov3 : Cov2 {
  Both *self() override { return nullptr; }
};
struct Fin final : Key {
  void g() override { printf("Fin::g\n"); }
};
struct Big {
  long a, b, c, d;
};
struct M1 {
  virtual Big big(Big x, double d, Named n) {
    x.a = d;
    return x;
  }
  virtual int i() { return 1; }
  int m1 = 1;
};
struct M2 {
  virtual Big big(Big x, double d, Named n) {
    x.b = d;
    return x;
  }
  virtual int j() { return 2; }
  int m2 = 2;
};
struct M3 : M1, M2 {
  Big big(Big x, double d, Named n) override {
    x.c = d * m1 + m2 + n.pad;
    return x;
  }
  int j() override { return m2 * 10; }
};
void call(Shape &s) { printf("%s %d %d\n", s.name(), s.area(), s.twice()); }
// The implicit assignment of the last class overrides that of the first one.
struct Assigned;
struct AssignsDerived {
  virtual AssignsDerived &operator=(const Assigned &) { return printf("not overridden\n"), *this; }
};
struct Between : AssignsDerived {};
struct Assigned : Between {
  int i = 0;
};
int main() {
  Sq sq(3);
  call(sq);
  Both b;
  call(b);
  Named *n = &b;
  printf("%s\n", n->label());
  printf("%s\n", b.Sq::name());
  printf("%s\n", n->Named::label());
  Shape *p = new Both;
  delete p;
  Named *q = new Both;
  delete q;
  Key k;
  k.f();
  Key *kp = &k;
  kp->f();
  kp->g();
  Fin fin;
  Key &kr = fin;
  kr.g();
  fin.g();
  fin.f();
  {
    Ctor2 c;
  }
  Cov2 c2;
  Cov *c = &c2;
  printf("%d %d\n", c->self() == static_cast<Named *>(&c2.b), &c->ref() == c);
  Cov3 c3;
  c = &c3;
  printf("%d %d\n", c->self() == nullptr, c3.self() == nullptr);
  M3 m;
  M1 *m1 = &m;
  M2 *m2 = &m;
  Big x{1, 2, 3, 4};
  Named nn;
  Big y = m1->big(x, 2.5, nn), z = m2->big(x, 3.5, nn);
  printf("%ld %ld %ld %ld %d %d\n", y.a, y.c, z.b, z.c, m2->j(), m1->i());
  printf("%zu %zu %zu %zu\n", sizeof(Both), sizeof(M3), sizeof(Cov2), sizeof(Key));
  b = Both();
  n = &b;
  Sq sq2 = b;
  call(sq2);
  Assigned from, to;
  from.i = 7;
  static_cast<AssignsDerived &>(to) = from;
  printf("%d\n", to.i);
}
