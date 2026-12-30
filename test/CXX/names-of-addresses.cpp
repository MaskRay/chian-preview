// Arguments of templates that are addresses: those of functions have a conversion to the type of the parameter.
// RUN: env CXXFLAGS=-std=c++20 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t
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

int main() {
  object<s>(), object<cs>(), pointer<&s>(), pointer<&cs>(), S().m<s>();
  several<&i, list, &list[1], &ref, &s.b, nullptr>(), array<list>(), row<table>(), row<&table[1]>();
  function<quiet>(), function<loud>(), reference<quiet>(), reference<loud>();
  field<&S::a>(), field<&S::b>(), method<&S::g>();
  typed<const S &, s>(), typed<const S *, &s>(), any<s>(), any<cs>(), any<&s>();
  Class<s>().f(), deduced(Class<s>()), variable<s> = 2;
}
