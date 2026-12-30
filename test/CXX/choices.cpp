// What the front end chose wrongly without a word: a function of an overload set by its constraints, the layout of a
// union that only partial specializations define, the type of what a nested lambda copies, and what can throw.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);

template <int N> struct A {
  static int which() requires(N > 5) { return 1; }
  static int which() requires(N <= 5) { return 2; }
  int member() requires(N > 5) { return 3; }
  int member() requires(N <= 5) { return 4; }
};

template <class... T> union U;
template <class T, class... Ts> union U<T, Ts...> {
  T first;
  double other;
};

struct Throws {
  ~Throws() noexcept(false) { throw 7; }
};
void destroy(Throws *p) { delete p; }

int main() {
  int (*f)() = &A<1>::which, (*g)() = &A<9>::which;
  int (A<1>::*m)() = &A<1>::member;
  A<1> a;
  printf("%d %d %d\n", f(), g(), (a.*m)());

  U<int> u;
  u.other = 0;
  u.first = 5;
  printf("%zu %d\n", sizeof u, *reinterpret_cast<int *>(&u));

  int x = 1;
  auto outer = [=] {
    auto inner = [=]() mutable { return x += 2; };
    return inner() + inner();
  };
  printf("%d %d\n", outer(), x);

  printf("%d\n", noexcept(delete (Throws *)nullptr));
  try {
    destroy(new Throws);
  } catch (int i) {
    printf("caught %d\n", i);
  }
}
