// RUN: env CXXFLAGS=-std=c++23 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t output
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

int main() {
  operators(), special_members(), conversions();
  SHOW(InLambdas{4}.all());
}
