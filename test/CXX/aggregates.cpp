// Default initializers of aggregates, what this is outside of bodies, order of evaluation, parts of temporaries.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct T { int i; T(int i) : i(i) { printf("T%d ", i); } T(const T &o) : i(o.i) { printf("copy%d ", i); } ~T() { printf("~T%d ", i); } };
struct Inner { int x; int y = x + 1; int z = this->y * 2; }; struct Outer { int i; int j = i * 10; Inner in{j}; Inner late = {i, 5}; unsigned bits : 5 = j; int f() { return i + j; } int k = f(); };
struct Held { T a; int n = a.i + 1; T b{n}; }; union Number { char c; long l = -42; }; struct Unnamed { union { char c = 10; long l; }; int after = c; }; Outer global{7}; Number number{}; Number given{4}; int constants[] = {Inner{3}.z, Outer{1}.k};
struct Late { void f() noexcept(later); void g(int p) noexcept(sizeof(p) == size && noexcept(f())); static const bool later = true; enum { size = 4 }; int i; auto h() const -> decltype(&i) { return &i; } auto m() -> decltype(this) { return this; } auto p() -> decltype(m()->i) { return i; } }; void Late::f() noexcept(true) {}
void print(const Outer &o) { printf("%d %d %d %d %d %d %d %d %u %d\n", o.i, o.j, o.in.x, o.in.y, o.in.z, o.late.x, o.late.y, o.late.z, o.bits, o.k); }
struct Base { int i[2]; T t; virtual int f() { return i[1]; } virtual ~Base() { printf("~Base "); } Base() : i{1, 2}, t(9) {} }; struct Derived : Base { T own{8}; };
int step; int order(int expected) { printf("%s ", step == expected ? "ok" : "bad"); return ++step; } struct Assigned { virtual Assigned &operator=(const Assigned &) { printf("= "); return *this; } Assigned &operator+=(T) { printf("+= "); return *this; } }; Assigned &operator-=(Assigned &a, T t) { printf("-= "); return a; }
Assigned &at(int expected) { static Assigned *objects = new Assigned[2]; return objects[order(expected) & 1]; } T value(int expected) { return T(order(expected)); }
// The temporaries of references to const types are const, those of the others are not.
struct Bound { const int &a; int &&b; const T &c; const int (&d)[2]; };
Bound bound = {1, 2, 3, {4, 5}};
// Folding a literal or a temporary adds nodes and lists to the body that has it. ASan shows references to the old ones.
extern int unknown;
#define K !__builtin_constant_p(unknown)
struct LiteralMember { const int *p = (const int[14]){K, K, K, K, K, K, K, K, K, K, K, K, K, K}; };
struct Element { int n; constexpr Element(int n) : n(n) {} };
struct Refs { const Element &a, &b, &c, &d; };
void growing_bodies() {
  LiteralMember literal;
  printf("%d\n", literal.p[13]);
  static Refs refs[] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}, {13, 14, 15, 16}, {17, 18, 19, 20}};
  printf("%d %d %d\n", refs[0].a.n, refs[2].b.n, refs[4].d.n);
}
// The members behind a base or a [[no_unique_address]] member can be in its tail padding. They are zeroed, too.
namespace tail_padding {
struct Initialized { int i; const char *s = "s"; int j{i}; };
struct Constructed { long l; int i; Constructed(int i) : l(i), i(i) {} };
struct A : Initialized { char c[3]; };
struct B : Constructed { char c[3]; };
struct C { [[no_unique_address]] Constructed m; char c[3]; };
template <class T> [[gnu::noinline]] void show(const T &t) { printf("%d %d %d %d\n", int(sizeof(T)), t.c[0], t.c[1], t.c[2]); }
[[gnu::noinline]] void fill() { volatile char bytes[256]; for (volatile char &c : bytes) c = -4; }
template <class T> [[gnu::noinline]] void test() { T t{300}; show(t); }
// The call returns the object in registers.
struct Padded { int i; short s; char a; Padded() : i(1), s(2), a(3) {} };
struct Wide { long l; char a[5]; Wide() : l(1), a{1, 2, 3, 4, 5} {} };
// On arm64, the register pair is one value, of which 13 bytes are stored.
struct Overaligned { alignas(16) long l; int i; char a = 9; Overaligned() : l(1L << 40), i(7) {} };
struct Short { alignas(16) int i; Short() : i(7) {} };
template <class T> [[gnu::noinline]] T make() { T t; volatile char zero = 0; return zero ? T() : t; }
template <class T> struct D { [[no_unique_address]] T m; char c[3]; };
template <class T> struct E { [[no_unique_address]] T m = make<T>(); char c[3]; E() = default; };
template <class T> [[gnu::noinline]] void testCall() { D<T> t{make<T>()}; show(t); }
template <class T> [[gnu::noinline]] void testAligned() { D<T> t{make<T>()}; show(t), printf("%d\n", t.m.i); }
template <class T> [[gnu::noinline]] void testDefault() { E<T> t = E<T>(); show(t); }
// The call returns the object in memory, and the function writes to its tail padding, too.
struct Large { long l, m; int i; Large() : l(1), m(2), i(3) {} };
[[gnu::noinline]] Large makeLarge() { Large result; __builtin_memset((void *)&result, -4, sizeof(Large)); return result; }
struct F : Large { char c[3]; };
struct H { [[no_unique_address]] D<Large> d; char e; };
struct Constants { [[no_unique_address]] Large m; char c[3]; int n[9]; };
// The values of the other members are copied first. T() sets the object to zero before the constructor runs.
struct Zeroed { long l; char a = 7; };
struct Copied { [[no_unique_address]] Zeroed m; char c[3] = {1, 2, 3}; int n[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9}; };
[[gnu::noinline]] void testZeroed() { Copied t{Zeroed()}; show(t), printf("%d\n", t.m.a); }
[[gnu::noinline]] void testLarge() {
  D<Large> d{makeLarge()};
  show(d);
  F f{makeLarge()};
  show(f);
  H h{{makeLarge()}};
  show(h.d), printf("%d\n", h.e);
  Constants constants{makeLarge(), {5, 6, 7}, {1, 2, 3, 4, 5, 6, 7, 8, 9}};
  show(constants);
  F array[2] = {{makeLarge()}, {makeLarge(), {8, 9}}};
  show(array[0]), show(array[1]);
}
void run() {
  fill(), test<A>();
  fill(), test<B>();
  fill(), test<C>();
  fill(), testCall<Padded>();
  fill(), testCall<Wide>();
  fill(), testDefault<Padded>();
  fill(), testDefault<Wide>();
  fill(), testAligned<Overaligned>();
  fill(), testAligned<Short>();
  testLarge();
  fill(), testZeroed();
  static_assert(sizeof(A) == 24 && sizeof(B) == 16 && sizeof(C) == 16);
}
} // namespace tail_padding
int main() {
  growing_bodies();
  tail_padding::run();
  print(global); print(Outer{2, 3}); Outer o[2] = {{1}, {2, 4, {5}}}; print(o[0]), print(o[1]); auto *p = new Outer{6}; print(*p); delete p; printf("%ld %d %d %d %d\n", number.l, given.c, constants[0], constants[1], Unnamed{}.after); { Held h{1}; printf("%d %d\n", h.n, h.b.i); } printf("\n");
  static_assert(noexcept(Late().f()) && noexcept(Late().g(1)) && __is_same(decltype(Late().h()), const int *)); Late l{}; printf("%d\n", l.p() + (l.m() == &l));
  { const int &r = Derived().i[1]; printf("part%d ", r); T &&t = static_cast<Derived &&>(Derived()).t; const T &own = Derived().own; printf("%d\n", own.i); } printf("\n"); { static const int &r = Derived().t.i; printf("%d\n", r); }
  at(1) = at(0); step = 0; at(1) += value(0); step = 0; at(1) -= value(0); printf("\n"); int a[4] = {1, 2, 3, 4}, b = 1, *x = a; int r = (b = 3, 2)[(b *= 2, x)]; printf("%d %d\n", b, r); r = (b = 4, x)[(b *= 2, 3)]; printf("%d %d\n", b, r);
}
