// The operator delete that frees if a constructor throws: a template or not, and none if several match.
// RUN: env CXXFLAGS=-std=c++20 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
using size = decltype(sizeof 0);
alignas(16) char memory[64];
template <int I> struct Tag {};
template <int I> void *operator new(size, Tag<I>) { return memory; }

template <int I>
  requires(I < 2)
void operator delete(void *, Tag<I>) {
  printf("template %d\n", I);
}
void operator delete(void *, Tag<1>) { printf("not reached\n"); }
template <class T>
void operator delete(void *, T)
  requires(sizeof(T) == 1 && __is_same(T, Tag<2>))
{
  printf("constrained\n");
}

struct Throws {
  Throws(int) { throw 1; }
};
struct Members : Throws {
  using Throws::Throws;
  void *operator new(size, int, const char) { return memory; }
  template <class T, class U> void operator delete(void *, T, U) {
    printf("member %d %d\n", __is_same(T, int), __is_same(U, char));
  }
  template <class T> void operator delete(void *, T *, T) { printf("not reached\n"); }
  void *operator new(size, ...) { return memory; }
  void operator delete(void *, ...) { printf("variadic\n"); }
};
template <class F> void attempt(F f) {
  try {
    f();
  } catch (int) {
    printf("caught\n");
  }
}
int main() {
  attempt([] { new (Tag<0>{}) Throws(1); });
  attempt([] { new (Tag<1>{}) Throws(1); });
  attempt([] { new (Tag<2>{}) Throws(1); });
  attempt([] { new (Tag<3>{}) Throws(1); });
  attempt([] { new (1, 'a') Members(1); });
  attempt([] { new (1.0) Members(1); });
}
