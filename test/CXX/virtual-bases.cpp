// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct V {
  int v;
  V(int x = 1) : v(x) { printf("V(%d)\n", x); }
  virtual ~V() { printf("~V\n"); }
  virtual int f() { return v; }
  virtual V *me() { return this; }
};
struct L : virtual V {
  int l = 2;
  L() : V(10) { printf("L %d\n", f()); }
  int f() override { return v + l; }
  ~L() { printf("~L %d\n", f()); }
};
struct R : virtual V {
  int r = 3;
  R() : V(20) { printf("R %d\n", f()); }
  virtual int g() { return r; }
  R *me() override { return this; }
  ~R() { printf("~R\n"); }
};
struct D : L, R {
  int d = 4;
  D() : V(30) { printf("D %d\n", f()); }
  int f() override { return v + l + r + d; }
  D *me() override { return this; }
  ~D() { printf("~D\n"); }
};
struct D2 : D {
  int e = 5;
  int g() override { return f() + e; }
};
struct N {
  virtual int n() { return 100; }
}; // nearly empty
struct N1 : virtual N {
  int a = 1;
  int n() override { return 101 + a; }
};
struct N2 : virtual N {
  int b = 2;
  virtual int m() { return b; }
};
struct N3 : N2, N1 {
  int c = 3;
};
struct N4 : N1, N2 {
  int c = 3;
  int n() override { return c; }
};
struct E {};
struct VE : virtual E {
  int x = 1;
};
struct VE2 : VE, virtual E {};
struct Plain {
  long p = 9;
};
struct VP : virtual Plain {
  int q = 8;
};
struct VP2 : VP {
  int z = 7;
};
int read(V &v) { return v.f(); }
int readp(Plain &p) { return p.p; }
int nn(N &n) { return n.n(); }
// Tables need thunks for bases that a class only shares with another one.
struct Shared { virtual ~Shared(); virtual Shared *clone(); virtual int f(); };
struct Empty {};
struct Left : virtual Shared, Empty { virtual int f(); virtual ~Left(); virtual Left *clone(); long b; };
struct Both : virtual Left, virtual Shared { ~Both(); char c; };
struct Most : Both { virtual Most *clone() { return this; } Empty e; int d : 8; };
Shared::~Shared() {}
Shared *Shared::clone() { return this; }
int Shared::f() { return 0; }
Left::~Left() {}
Left *Left::clone() { return this; }
int Left::f() { return 1; }
Both::~Both() {}
// The offsets of the functions of B2 are as declared, although its table has a() of the primary base first.
struct A2 {
  virtual int a() { return 1; }
};
struct B2 : virtual A2 {
  int n = 5;
  virtual int b() { return n; }
  int a() override { return n + 1; }
};
struct C2 {
  virtual int c() { return 2; }
};
struct F2 : C2, B2 {};
struct G2 : virtual F2 {
  int m = 7;
  int b() override { return m; }
};
int call(B2 &x) { return x.a() * 10 + x.b(); }

// The offsets in the table have the order of the declarations, not that of the definitions.
struct Ordered {
  virtual int first();
  virtual int second();
  long x = 1;
};
struct Overrides : virtual Ordered {
  int first() override;
  int second() override;
};
int Ordered::second() { return 2; }
int Ordered::first() { return 1; }
int Overrides::second() { return 4; }
int Overrides::first() { return 3; }

// {} calls the constructor of a class whose base class has a virtual base: such a class is not an aggregate.
struct Initialized {
  int i = 93;
};
struct Between : virtual Initialized {
  int b = 80;
};
struct Indirect : Between {
  int n = 49;
};
struct Holder {
  Indirect member;
  int last;
};
Indirect of_file{};
void testIndirect() {
  static_assert(!__is_aggregate(Indirect) && __is_aggregate(Holder));
  const Indirect local{};
  Indirect array[2]{}, *allocated = new Indirect{};
  Holder holder{{}, 6}, empty{};
  printf("%d %d %d %d %d %d\n", local.i, local.b, local.n, array[1].i, allocated->i, of_file.i);
  printf("%d %d %d %d\n", holder.member.i, holder.last, empty.member.i, empty.last);
  delete allocated;
}
int main() {
  testIndirect();
  {
    G2 g;
    F2 f;
    printf("%d %d %d\n", call(g), call(f), static_cast<A2 &>(g).a());
  }
  Most most;
  Shared *shared = &most;
  printf("%d %d\n", shared->clone() == shared, shared->f());
  {
    L l;
    printf("%d %d\n", read(l), l.v);
  }
  {
    D d;
    printf("%d %d %d\n", read(d), d.v, d.g());
    R &r = d;
    V &v = d;
    printf("%d %d %d\n", r.g(), v.me() == &v, static_cast<V *>(r.me()) == &v);
  }
  {
    D2 d;
    R *r = &d;
    printf("%d %d\n", r->g(), read(*r));
    D2 e = d;
    e = d;
    printf("%d\n", read(e));
  }
  V *p = new D2;
  delete p;
  R *q = new D;
  delete q;
  N1 n1;
  N2 n2;
  N3 n3;
  N4 n4;
  printf("%d %d %d %d %d\n", nn(n1), nn(n2), nn(n3), nn(n4), ((N2 &)n3).m());
  N2 &b = n3;
  printf("%d\n", b.n());
  VE ve;
  VE2 ve2;
  VP2 vp;
  printf("%d %d\n", readp(vp), ((VP &)vp).p);
  printf("%zu %zu %zu %zu %zu %zu %zu %zu %zu\n", sizeof(L), sizeof(D), sizeof(D2), sizeof(N3), sizeof(N4), sizeof(VE),
         sizeof(VE2), sizeof(VP), sizeof(VP2));
  Plain *z = (VP2 *)0;
  printf("%d\n", z == 0);
}
