// A definition outside of its class template does not see the names that the class gives to the parameters.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
const int N = 7;
using T = char;
const int K = 9;
template <int N> struct A {
  int f();
  struct B {
    int g();
  };
  template <int K> int h();
  static int v;
  template <class U> struct C {
    int m();
  };
};
template <int M> int A<M>::f() { return N; }
template <int M> int A<M>::B::g() { return N; }
template <int M> template <int L> int A<M>::h() { return N * 10 + K; }
template <int M> int A<M>::v = N;
template <int M> template <class U> int A<M>::C<U>::m() { return N; }
template <class T> struct D {
  int f(int = sizeof(T));
  int g();
};
template <class U> int D<U>::f(int x) { return x * 100 + sizeof(T); }
template <class U> int D<U>::g() {
  T c[3];
  return sizeof c;
}
template <int N> struct P;
template <int M> struct Q {
  template <int N> struct R {
    int f();
  };
};
template <int M> template <int J> int Q<M>::R<J>::f() { return N; }
template <int N> struct Outer {
  struct Inner;
};
template <int M> struct Outer<M>::Inner {
  int f();
  static constexpr int N = M + 1;
  struct Deep {
    int g();
  };
};
template <int L> int Outer<L>::Inner::f() { return N * 10 + L; }
template <int L> int Outer<L>::Inner::Deep::g() { return N; }
int M = 5;
template <int J> struct Other {
  struct Inner;
};
template <int M> struct Other<M>::Inner {
  int f();
};
template <int J> int Other<J>::Inner::f() { return M; }
int main() {
  printf("%d %d %d\n", Outer<3>::Inner().f(), Outer<3>::Inner::Deep().g(), Other<1>::Inner().f());
  printf("%d %d %d %d %d\n", A<1>().f(), A<1>::B().g(), A<1>().h<2>(), A<1>::v, A<1>::C<int>().m());
  printf("%d %d %d\n", D<long>().f(), D<long>().g(), Q<3>::R<4>().f());
}
