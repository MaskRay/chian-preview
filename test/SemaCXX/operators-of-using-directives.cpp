// Operators that using-directives name
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
namespace M {
class X {};
inline X operator-(int, X);
template <typename T> class Y {};
typedef Y<float> YFloat;
namespace yfloat {
YFloat operator-(YFloat, YFloat);
}
using namespace yfloat;
class Other {
  void foo(YFloat a, YFloat b);
};
void in(YFloat a, YFloat b) { a - b; }
} // namespace M
void M::Other::foo(YFloat a, YFloat b) { YFloat c = a - b; }
namespace a {
struct X {};
} // namespace a
namespace b {
int operator+(a::X, a::X);
}
namespace c {
int operator+(int, a::X);
using namespace b;
int f(a::X x) { return x + x; } // expected-error {{invalid operands to binary expression ('a::X' and 'a::X')}}
} // namespace c
namespace d {
using namespace b;
int f(a::X x) { return x + x; }
} // namespace d
namespace e {
namespace in {
int operator+(a::X, a::X);
}
int operator+(int, a::X);
using namespace in;
int f(a::X x) { return (x + x) + x; }
} // namespace e
namespace g {
int f(a::X x) {
  using namespace e;
  return (x + x) + (1 + x);
}
int h(a::X x) {
  using namespace e::in;
  return x + x + 1;
}
int k(a::X x) { return x + x; } // expected-error {{invalid operands to binary expression ('a::X' and 'a::X')}}
} // namespace g
namespace h1 {
int operator+(a::X, a::X);
}
namespace h2 {
using namespace h1;
}
namespace h3 {
using namespace h2;
int f(a::X x) { return x + x; }
} // namespace h3
namespace i1 {
long operator+(a::X, a::X);
using namespace h1;
int f(a::X x) { return x + x; }
} // namespace i1
namespace j1 {
namespace k1 {
int f(a::X x) { return x + x; } // expected-error {{invalid operands to binary expression ('a::X' and 'a::X')}}
} // namespace k1
using namespace h1;
} // namespace j1
namespace j2 {
int g(a::X x) { return x + x; } // expected-error {{invalid operands to binary expression ('a::X' and 'a::X')}}
using namespace h1;
template <class T> int f2(T x) { return x + x; }
int r2 = f2(a::X());
} // namespace j2
namespace l1 {
namespace m {
int operator-(a::X, a::X);
}
using namespace m;
int operator-(a::X, a::X);
int f(a::X x) { return x - x; } // expected-error {{use of overloaded operator '-' is ambiguous}}
} // namespace l1
namespace n1 {
namespace {
int operator*(a::X, a::X);
}
inline namespace v {
int operator*(int, a::X);
}
int f(a::X x) { return x * x * x; }
} // namespace n1
struct C {
  int f(a::X x);
};
namespace o {
int operator/(a::X, int);
struct C {
  int f(a::X x);
};
using namespace h1;
} // namespace o
int o::C::f(a::X x) { return x / 1 + (x + x); }
int C::f(a::X x) { return x + x; } // expected-error {{invalid operands to binary expression ('a::X' and 'a::X')}}
