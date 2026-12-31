// Arguments of templates that are addresses: those of functions have a conversion to the type of the parameter.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
struct S {
  int a = 0;
  const int b = 1;
  void f() const {}
  void g() noexcept {}
  template <const S &> int m() { return 1; }
} s;
extern const S cs{};
int i, list[3], table[2][3];
int &ref = s.a;
void quiet() noexcept {}
void loud() {}

template <const S &> int object() { return 1; }
template <const S *> int pointer() { return 1; }
template <const int *...> int several() { return 1; }
template <const int (&)[3]> int array() { return 1; }
template <const int (*)[3]> int row() { return 1; }
template <void (*)()> int function() { return 1; }
template <void (&)()> int reference() { return 1; }
template <const int S::*> int field() { return 1; }
template <void (S::*)()> int method() { return 1; }
template <class T, T v> int typed() { return 1; }
template <const auto &> int any() { return 1; }
template <const auto *> int any() { return 2; }
template <const S &> int variable = 1;
// No conversion: there is one class template.
template <const S &r> struct Class {
  int f() { return 1; }
};
template <const S &r> int deduced(Class<r>) { return 1; }

// The parameter of each template says which function a name stands for, and what a list or a value makes.
void overloaded() {}
void overloaded(int) {}
struct Literal {
  int a, b = 2;
  constexpr Literal(int a) : a(a) {}
  constexpr Literal(int a, int b) : a(a), b(b) {}
};
template <void f()> int each() { return 1; }
template <void f(int)> int each(int) { return 2; }
template <class T, T *p> int each() { return 3; }
template <class T, class U> int each() { return 4; }
template <Literal l> int made() { return l.a; }
template <class T> int made() { return 5; }
template <int... I> int numbers() { return (I + ...); }
template <class... T> int numbers() { return 6; }
template <class T> int instance() { return numbers<{sizeof(T)}, {1}>() + made<{sizeof(T), 1}>(); }
int (*pointer_to_made)() = made<7>;
class Friendly {
  static const int n = 8;
  friend int made<9>();
};
template <> int made<9>() { return Friendly::n; }
template <class T, int... I> auto in_result(T) -> decltype(each<overloaded>() + made<{I...}>() + numbers<{I}...>()) {
  return 1;
}
void several_templates() {
  each<overloaded>(), each<&overloaded>(1), each<void(int), overloaded>(), each<int, char>();
  made<2>(), made<{3}>(), made<{3, 4}>(), made<Literal{5}>(), made<int>();
  numbers<{1}, 2, {}>(), numbers<int, char>(), instance<char>();
  made<9>(), in_result<int, 1, 2>(3);
}

// Parts of objects: different values have different names.
struct Complex {
  _Complex int i;
  _Complex double d;
};
template <Complex c> int complex() {
  return __real__ c.i * 1000 + __imag__ c.i * 100 + __real__ c.d * 10 + __imag__ c.d;
}
struct Pointer {
  const int *p;
};
template <Pointer p> bool is_end() { return p.p == &s.b; }
struct Constants {
  const int a[2][2];
  const struct {
    const int *const p[2];
  } b;
};
template <Constants c> int constants() { return c.a[0][1]; }
int parts() {
  return complex<Complex{{1, 2}}>() + complex<Complex{{1, 3}}>() + complex<Complex{{0, -1}, {0, 2}}>() +
         complex<Complex{{1, 0}, {1, 0}}>() + is_end<Pointer{&s.b}>() + is_end<Pointer{&list[0] + 3}>() +
         is_end<Pointer{&i + 1}>() + constants<Constants{{{1, 2}, {3}}, {&i, &i}}>();
}

int main() {
  __builtin_printf("%d\n", parts());
  several_templates(), pointer_to_made();
  object<s>(), object<cs>(), pointer<&s>(), pointer<&cs>(), S().m<s>();
  several<&i, list, &list[1], &ref, &s.b, nullptr>(), array<list>(), row<table>(), row<&table[1]>();
  function<quiet>(), function<loud>(), reference<quiet>(), reference<loud>();
  field<&S::a>(), field<&S::b>(), method<&S::g>();
  typed<const S &, s>(), typed<const S *, &s>(), any<s>(), any<cs>(), any<&s>();
  Class<s>().f(), deduced(Class<s>()), variable<s> = 2;
}
