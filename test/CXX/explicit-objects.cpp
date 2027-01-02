// RUN: env CXXFLAGS=-std=c++23 %S/Inputs/compare.sh %s %t output
// Operators, conversion functions, special members and lambdas with an explicit object parameter.
extern "C" int printf(const char *, ...);
#define SHOW(x) printf("%d: %d\n", __LINE__, int(x))

struct Operators {
  int v;
  Operators &operator=(this Operators &self, int i) { return self.v = i, self; }
  Operators *operator->(this Operators &self) { return &self; }
  int operator[](this Operators &self, int i) { return self.v + i; }
  int operator()(this Operators self) { return self.v * 2; }
  Operators &operator++(this Operators &self) { return ++self.v, self; }
  Operators operator+(this Operators a, Operators b) { return {a.v + b.v}; }
  auto operator<=>(this const Operators &a, int i) { return a.v - i; }
};
void operators() {
  Operators a{1}, b{2};
  a = 5, ++a;
  SHOW(a->v + a[1] * 10 + a() * 100 + (a + b).v * 1000);
  SHOW(a <=> 1);
}

struct Defaulted {
  Operators part;
  Defaulted &operator=(this Defaulted &, const Defaulted &) = default;
};
struct Assigned {
  int v;
  Assigned &operator=(this Assigned &self, const Assigned &o) { return self.v = o.v + 1, self; }
};
struct Whole {
  Assigned parts[2];
};
void special_members() {
  Defaulted a{{1}}, b{{2}};
  a = b;
  Whole c{{{1}, {2}}}, d{{{3}, {4}}};
  c = d;
  SHOW(a.part.v + c.parts[0].v * 10 + c.parts[1].v * 100);
}

struct Converted {
  int v;
  operator int(this auto &&self) { return self.v; }
  explicit operator bool(this const Converted &self) { return self.v > 3; }
};
struct ToAny {
  int v;
  template <class R, class Self> operator R(this Self &&self) { return R(self.v); }
};
void conversions() {
  Converted a{3};
  int i = a;
  long l = ToAny{4};
  if (Converted{4})
    ++i;
  SHOW(i + (a ? 10 : 20) + Converted{5} + l * 100);
}

struct InLambdas {
  int n;
  int plus(this InLambdas &self, int i) { return self.n + i; }
  int times(this auto &self, auto i) { return self.n * i; }
  int all() {
    return [&](auto i) { return plus(i) + times(i) * 10; }(2) + [this](int i) { return plus(i); }(3) * 100;
  }
};

// A function with an explicit object is no value either.
struct Explicit {
  int operator()(this const Explicit &) { return 1; }
};
struct Static {
  static int operator()() { return 1; }
};
template <class T> constexpr bool is_value = requires(T &t) { (void)t.operator(); };
static_assert(!is_value<Explicit> && is_value<Static>);

// Beside functions without one, and through the address, where the object is an argument.
template <class T> concept Any = true;
struct Mixed {
  int f(this const Mixed &) { return 1; }
  int f() & { return 2; }
  static int f(int = 0) { return 3; }
  int g(this Mixed, long) { return 4; }
  static int g(int) { return 5; }
  int h(this Mixed, long) { return 6; }
  int h(int) { return 7; }
  template <auto N> int i(this auto &&, const char (&)[N]) { return 8; }
  static int i(auto &&) { return 9; }
  template <class T> int j(this Mixed, T *, int = 0) { return 10; }
  template <class T> int j(T) { return 11; }
  template <class T> int k(this T) { return 12; }
  int l(Any auto) { return 13; }
  int l(this Mixed &, auto) { return 14; }
  int all() { return i("123") * 100 + i(1); }
};
void mixed() {
  Mixed m;
  InLambdas in{2};
  SHOW((&Mixed::f)(Mixed())), SHOW((&Mixed::f)()), SHOW((&Mixed::f)(1));
  SHOW(m.g(1)), SHOW(m.g(1L)), SHOW((&Mixed::g)(m, 1)), SHOW(m.h(1)), SHOW(m.h(1L));
  SHOW(m.all()), SHOW(m.i("1")), SHOW(m.j(&m)), SHOW(m.j(1));
  SHOW(m.l(1)), SHOW((&Mixed::k)(m)), SHOW((&Mixed::k<Mixed>)(m)), SHOW((&InLambdas::plus)(in, 3));
}

// The object is a parameter of the function types that partial ordering compares for an address.
struct Ordered {
  int f(this auto &) { return 1; }
  static int f(auto &&) { return 2; }
  int g(this auto &&) { return 1; }
  static int g(auto &) { return 2; }
  int h(this auto &) requires true { return 1; }
  static int h(auto &) { return 2; }
};
// It is none of the parameters that constraints need to be the same for a call.
template <class T> struct Constrained {
  int f(this Constrained &) requires true { return 1; }
  static int f() { return 2; }
};
void testOrdered() {
  Ordered o;
  int (*h)(Ordered &) = &Ordered::h;
  Constrained<int> c;
  printf("%d %d\n", h(o), c.f());
  int (*f)(Ordered &) = &Ordered::f, (*g)(Ordered &) = &Ordered::g, (*rvalue)(Ordered &&) = &Ordered::f;
  printf("%d %d %d\n", f(o), g(o), rvalue(Ordered()));
}
// For functions that a using-declaration names, the implicit object parameter has the type of the class with the
// using-declaration, so it takes the object as well as a deduced explicit one, and the function is no template.
struct Named {
  template <class T> int f(this T, int) { return 1; }
  int f(int) const { return 2; }
  template <class T> int operator()(this T &, int) { return 1; }
  int operator()(int) { return 2; }
  template <class T> int operator=(this T, int) { return 1; }
  int operator=(int) const { return 2; }
};
struct Naming : Named {
  using Named::f, Named::operator(), Named::operator=;
  int inside() {
    return f(1) * 10 + [this] { return f(1); }();
  }
};
struct NotNaming : Named {};
struct Further : Naming {};
void testUsing() {
  Naming n;
  NotNaming o;
  Further p;
  printf("%d %d %d\n", n.f(1), o.f(1), p.f(1));
  printf("%d %d %d\n", n(1), o(1), p(1));
  printf("%d %d %d\n", n = 1, n.Naming::f(1), n.inside());
}
// A function of the class hides one that a using-declaration names if the parameters without the objects are the same
// and the objects correspond, or one of the functions is static.
template <class T, class... A> char called(T &&t, A... args) {
  if constexpr (requires { static_cast<T &&>(t).f(args...); })
    return '0' + static_cast<T &&>(t).f(args...);
  else
    return '-';
}
#define HIDING(NAME, INHERITED, OWN, ...)                                                                              \
  struct NAME##Base {                                                                                                  \
    using C = NAME##Base;                                                                                              \
    INHERITED { return 1; }                                                                                            \
  };                                                                                                                   \
  struct NAME : NAME##Base {                                                                                           \
    using C = NAME;                                                                                                    \
    using NAME##Base::f;                                                                                               \
    OWN { return 2; }                                                                                                  \
  };                                                                                                                   \
  void test##NAME() {                                                                                                  \
    NAME a;                                                                                                            \
    const NAME b{};                                                                                                    \
    printf(#NAME " %c%c%c\n", called(a __VA_OPT__(, ) __VA_ARGS__), called(b __VA_OPT__(, ) __VA_ARGS__),              \
           called(NAME() __VA_OPT__(, ) __VA_ARGS__));                                                                 \
  }
HIDING(StaticConst, static int f(), int f() const)
HIDING(StaticRvalue, static int f(), int f() &&)
HIDING(ConstStatic, int f() const, static int f())
HIDING(StaticExplicit, static int f(), int f(this C &))
HIDING(ExplicitStatic, int f(this const C &), static int f())
HIDING(ImplicitExplicit, int f(), int f(this C &&))
HIDING(ImplicitValue, int f(), int f(this C))
HIDING(ValueImplicit, int f(this C), int f())
HIDING(ConstExplicit, int f() const, int f(this C &))
HIDING(RvalueExplicit, int f() &&, int f(this C &))
HIDING(Templates, template <class T> int f(T) const, template <class T> int f(this const C &, T), 1)
HIDING(StaticTemplate, template <class T> static int f(T), template <class T> int f(this C, T), 1)
HIDING(Heads, int f(auto) const, int f(this auto), 1)
void testHiding() {
  testStaticConst(), testStaticRvalue(), testConstStatic(), testStaticExplicit(), testExplicitStatic();
  testImplicitExplicit(), testImplicitValue(), testValueImplicit(), testConstExplicit(), testRvalueExplicit();
  testTemplates(), testStaticTemplate(), testHeads();
}
// The object of a static function is as good as any standard conversion, and better than a user-defined one.
struct FromAny {
  template <class T> FromAny(const T &) {}
};
struct BesideStatic {
  int f(this FromAny, int = 5) { return 1; }
  static int f() { return 2; }
  int g(this FromAny, int) { return 1; }
  static int g(auto &&) { return 2; }
  int h(this const BesideStatic &, int) { return 1; }
  static int h(long) { return 2; }
};
void testBesideStatic() {
  BesideStatic c;
  printf("%d %d %d\n", c.f(), c.g(1), c.h(1));
}
// The object of one template does not correspond to the parameter of the other.
struct ObjectOrParameter {
  int f(this auto) { return 1; }
  int f(auto) { return 2; }
  template <class T> int g(T) { return 3; }
  template <class T> int g(this T) { return 4; }
};

// x.B::f() passes x, also if its class has two bases with f. For an implicit object, B says which f is meant.
#pragma GCC diagnostic ignored "-Winaccessible-base"
namespace several_bases {
struct Counted {
  int copies = 0;
  Counted() = default;
  Counted(const Counted &o) : copies(o.copies + 1) {}
  Counted(Counted &&o) : copies(o.copies + 10) {}
};
struct A {
  int v = 0;
  int f(this auto self) { return self.id * 100 + self.counted.copies; }
  int f(int) { return v; }
  int g(this const auto &self) { return self.id; }
  operator int(this const auto &self) { return self.id; }
  operator long() const { return v; }
};
struct B : virtual A { static constexpr int id = 2; B() { v = 5; } };
struct C : A, B {
  static constexpr int id = 3;
  Counted counted;
  int implicit() { return B::g() * 10 + B::f(0); }
};
// The class of the object decides which function is better, not the class in front of the name.
struct D {
  int f(this auto &, auto) { return 1; }
  int g(long) { return 2; }
  int h(auto) { return 3; }
};
struct E : D {
  using D::f, D::g, D::h;
  int f(auto) { return 4; }
  int g(int) { return 5; }
  int h(this E, int) { return 6; }
};
struct F : D, E {};
void test() {
  C c;
  SHOW(c.B::f());
  F x;
  SHOW(x.E::f(1) * 10000 + x.E::g(1) * 1000 + x.E::g(1l) * 100 + x.E::h(1) * 10 + static_cast<E &>(x).f(1));
  SHOW(C().B::f());
  SHOW(static_cast<C &&>(c).B::f());
  SHOW(static_cast<C &&>(C()).B::f());
  SHOW(c.B::f(0));
  SHOW(C().B::g());
  SHOW(c.implicit());
  SHOW(C().B::operator int());
  SHOW(c.B::operator long());
}
} // namespace several_bases

int main() {
  several_bases::test();
  testBesideStatic();
  testHiding();
  testUsing();
  testOrdered();
  operators(), special_members(), conversions(), mixed();
  SHOW(InLambdas{4}.all());
  ObjectOrParameter object;
  SHOW(object.f() * 1000 + object.f(1) * 100 + object.g(1) * 10 + object.g());
}
