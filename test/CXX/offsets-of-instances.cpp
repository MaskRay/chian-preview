// Pointers to fields of class template instances that nothing else completes.
// RUN: %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);

template <class T> struct Dynamic { virtual ~Dynamic() {} int a; T b; };
struct Base { long pad; };
template <class T> struct Derived : Base { T a; };
template <class T> struct Plain { char a; T b; };
template <class T> struct Outer { struct Inner { char a; T b; }; };

template <class C, class M> long offsetOf(M C::*p) {
  long offset;
  __builtin_memcpy(&offset, &p, sizeof offset);
  return offset;
}

static long Dynamic<long>::*in_static = &Dynamic<long>::b;
template <class C> constexpr auto in_template = &C::b;
template <class C> struct Holder { static constexpr auto member = &C::b; };
template <class C> long argument(int C::*p = &C::a) { return offsetOf(p); }

int main() {
  printf("%ld %ld\n", offsetOf(&Dynamic<int>::b), offsetOf(&Derived<int>::a));
  printf("%ld %ld\n", offsetOf(&Plain<int>::b), offsetOf(&Outer<int>::Inner::b));
  printf("%ld %ld\n", offsetOf(in_static), offsetOf(in_template<Plain<short>>));
  printf("%ld %ld\n", offsetOf(Holder<Plain<double>>::member), argument<Dynamic<char>>());
  printf("%d\n", &Plain<char>::a == &Plain<char>::b);
}
