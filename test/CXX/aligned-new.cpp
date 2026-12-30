// RUN: env CXXFLAGS=-std=c++17 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t output
// The first new-expression declares std::align_val_t, <new> defines it later.
struct alignas(64) Wide {
  int n = 5;
};
Wide *make() { return new Wide[2]; }
using Size = decltype(sizeof(0));
template <class A> A alignmentOf(void (*)(void *, Size, A));
using Alignment = decltype(alignmentOf(&operator delete));
void *more = new (Alignment{128}) Wide;
#include <new>
extern "C" int printf(const char *, ...);
unsigned rest(void *p, unsigned n) { return (unsigned long)p % n; }
int main() {
  std::align_val_t same = Alignment{128};
  Wide *wide = make(), *one = new Wide;
  void *raw = operator new(256, same);
  printf("%d %u %u %u %u\n", wide[1].n + one->n, rest(wide, 64), rest(one, 64), rest(raw, 128), rest(more, 128));
  operator delete(raw, same);
  operator delete(more, same);
  delete one;
  delete[] wide;
}
