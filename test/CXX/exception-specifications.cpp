// RUN: env CXXFLAGS=-std=c++14 %S/Inputs/compare.sh %s %t output
// throw(X) and throw() call std::unexpected() for exceptions of other types
#include <exception>
extern "C" int printf(const char *, ...);
extern "C" void exit(int) noexcept;
struct A {
  int i;
};
struct B : A {
  B() { i = 2; }
};
struct Say {
  const char *s;
  ~Say() { printf("~%s ", s); }
};
static int mode;
static void unexpected() {
  printf("unexpected ");
  if (mode == 1)
    throw A{7};
  throw;
}
__attribute__((noinline)) void raise(int k) {
  if (k == 1)
    throw A{1};
  if (k == 2)
    throw B();
  if (k == 3)
    throw 3;
  if (k == 4)
    throw "s";
}
void some(int k) throw(A, const int &) {
  Say s{"some"};
  raise(k);
  printf("back ");
}
void outer(int k) throw(A) { some(k); }
void bad(int k) throw(A, std::bad_exception) {
  try {
    raise(k);
  } catch (int) {
    printf("caught int ");
    throw 'c';
  }
}
void all(int k) throw(...) { raise(k); }
template <class... T> void pack(int k) throw(T...) { raise(k); }
template <class T> void ofParameter(T x) throw(decltype(x)) { throw x; }
struct M {
  Say s;
  M(int k) throw(char *, const char *) : s{"member"} { raise(k); }
  void g() const throw(Inner);
  struct Inner {};
  // The members of a defaulted function can throw, too.
  struct Part {
    Part() { raise(3); }
  };
  struct Whole {
    Part p;
    Whole() throw(A) = default;
  };
};
void M::g() const throw(M::Inner) { throw Inner(); }
template <class F> void run(const char *name, F fn) {
  printf("%s: ", name);
  try {
    fn();
    printf("none\n");
  } catch (A &a) {
    printf("A %d\n", a.i);
  } catch (int i) {
    printf("int %d\n", i);
  } catch (std::bad_exception &) {
    printf("bad\n");
  } catch (const char *s) {
    printf("%s\n", s);
  } catch (M::Inner) {
    printf("Inner\n");
  }
}
void leave() {
  printf("unexpected\n");
  exit(0);
}
void nothing() throw() {
  Say s{"nothing"};
  raise(3);
}
// What a template argument or the bound of an array calls does not count for the operand of noexcept.
namespace constant_operands {
constexpr int f(int i) { return i; }
template <int N> struct Num { static constexpr int value = N; static void g(int = f(N)) noexcept {} };
template <class T> constexpr bool dependent = noexcept(Num<f(sizeof(T))>::value);
void run() {
  printf("%d %d %d %d\n", noexcept(Num<f(1)>::value), noexcept(Num<f(1)>::g(1)), noexcept(Num<f(1)>::g()), noexcept(Num<f(1)>()));
  printf("%d %d %d\n", noexcept(static_cast<char (*)[f(2)]>(nullptr)), noexcept(new int[f(2)]), dependent<int>);
}
} // namespace constant_operands
int main() {
  constant_operands::run();
  std::set_unexpected(unexpected);
  for (int k = 0; k != 4; ++k)
    run("some", [=] { some(k); });
  run("outer", [] { outer(1); });
  run("bad", [] { bad(3); });
  run("all", [] { all(4); });
  run("pack", [] { pack<>(0); });
  run("pack", [] { pack<char, A>(2); });
  run("parameter", [] { ofParameter(5); });
  run("lambda", [] { [](int k) throw(int) { raise(k); }(3); });
  run("M", [] { M m(4); });
  run("g", [] { M(0).g(); });
  mode = 1;
  run("some", [] { some(4); });
  run("outer", [] { outer(3); });
  run("pack", [] { pack<A>(3); });
  run("defaulted", [] { M::Whole w; });
  std::set_unexpected(leave);
  nothing();
}
