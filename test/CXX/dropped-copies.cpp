// The copy of what a conversion function returns is dropped before C++17, too, but not for a base.
// RUN: env CXXFLAGS=-std=c++14 %S/Inputs/compare.sh %s %t
// RUN: env CXXFLAGS=-std=c++17 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct Traced {
  Traced(int) { printf("make "); }
  Traced(const Traced &) { printf("copy "); }
  Traced(Traced &&) { printf("move "); }
  ~Traced() { printf("end\n"); }
};
struct Value { operator Traced() { return Traced(1); } };
struct Explicit { explicit operator Traced() { return Traced(2); } };
struct Reference {
  Traced t{3};
  operator Traced &&() { return static_cast<Traced &&>(t); }
};
struct Base : Traced { Base() : Traced(Value()) {} };
struct Member {
  Traced a, b;
  Member() : a(Value()), b{Value()} {}
};
template <class T> T convert() { return T(Value()); }
int main() {
  Traced direct((Value()));
  Traced list{Value()};
  Traced cast = static_cast<Traced>(Value());
  Traced from_explicit((Explicit()));
  Traced list_of_explicit{Explicit()};
  const Traced &extended = Traced(Value());
  convert<Traced>();
  delete new Traced(Value());
  Base base;
  Member member;
  Reference r;
  Traced from_reference(r);
}
