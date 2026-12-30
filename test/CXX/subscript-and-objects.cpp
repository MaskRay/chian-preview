// RUN: env CXXFLAGS=-std=c++23 %S/Inputs/compare.sh %s %t
// Static members among those with an explicit object, and static subscript operators.
struct S {
  static int f(S) { return 1; }
  int f(this S) { return 2; }
  static int operator[](int a, int b) { return a * 10 + b; }
};
template <class T> struct D {
  static int operator[](T t) { return int(t) + 1; }
  static int operator()(T t) { return int(t) + 2; }
};
int main() {
  S s;
  D<float> d;
  return !(S::f(s) == 1 && s.f() == 2 && s[1, 2] == 12 && S{}[3, 4] == 34 && d[1.0f] == 2 && D<bool>{}[true] == 2 &&
           D<float>{}(2.0f) == 4);
}
