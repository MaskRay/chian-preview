// A friend that a constraint ties to the class template around it has the name of a member, with an F.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
namespace n {
template <class T>
concept C = sizeof(T) >= 1;
template <class T, class U>
concept C2 = sizeof(T) >= sizeof(U);
template <class T> struct S {
  friend int a(S)
    requires C<T>
  {
    return sizeof(T);
  }
  friend bool operator==(S, S)
    requires C<T>
  {
    return true;
  }
  template <C2<T> U> friend int b(S, U) { return sizeof(T); }
  friend int c(S, C2<T> auto) { return 2; }
  template <class U>
  friend int d(S, U)
    requires C2<U, T>
  {
    return 3;
  }
  // Their constraints do not name T.
  friend int e(S) { return 4; }
  template <C U> friend int f(S, U) { return 5; }
  template <class U>
    requires C<U>
  friend int g(S, U) {
    return 6;
  }
  template <bool B> class In {
    using type = T;
    using pointer = type *;
    [[gnu::noinline]] friend int h(In)
      requires C<pointer>
    {
      return B;
    }
  };
};
struct P {
  template <C U> friend int i(P, U) { return 7; }
};
// Each instance has its own, also of templates.
struct Base {};
template <int N> struct Each : Base {
  template <class T>
  friend int j(Base &)
    requires(N > 0)
  {
    return N;
  }
};
// The type of the parameter is found before Trailing<Final> is complete, which needs Parent.
template <class T> struct Impl { template <class U> struct Token { U i; }; };
template <class B> class Trailing : Impl<B> {
  friend int k(B &, int i) { return i; }
  using Parent = typename Trailing::Impl;
public:
  using Parent::Token;
};
struct Final : Trailing<Final> { int f(Token<int> t) { return t.i; } };
} // namespace n
int main() {
  n::S<int> s;
  n::S<char> t;
  printf("%d %d %d\n", a(s), a(t), s == s);
  printf("%d %d %d %d\n", b(s, 1), b(t, 1), c(s, 1), d(s, 1));
  printf("%d %d %d\n", e(s), f(s, 1), g(s, 1));
  printf("%d %d\n", h(n::S<int>::In<true>()), i(n::P(), 1));
  n::Each<1> one;
  n::Each<2> two;
  printf("%d %d\n", j<int>(one), j<int>(two));
  n::Final final;
  printf("%d %d\n", final.f({8}), k(final, 9));
}
