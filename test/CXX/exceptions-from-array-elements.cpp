// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// The elements of an array that exist are destroyed together, behind the temporaries of the whole initializer.
extern "C" int printf(const char *, ...);
int fuse;
struct T {
  int i;
  T(int i = 0) : i(i) { start("+"); }
  T(const T &o) : i(o.i + 100) { start("c"); }
  ~T() { printf("-%d ", i); }
  void start(const char *how) {
    if (!--fuse)
      throw i;
    printf("%s%d ", how, i);
  }
};
int use(const T &t) { return t.i + 10; }

void filled() { T a[4] = {T(use(T(1))), T(use(T(2)))}; }
void filledNested() { T a[3][2] = {{T(use(T(1)))}, {T(use(T(2))), T(3)}}; }
struct Parts {
  T first;
  T a[3];
  T last;
};
void filledPart() { Parts s = {T(1), {T(use(T(2)))}, T(use(T(3)))}; }
void allocated() { delete[] new T[3]{T(use(T(1))), T(use(T(2)))}; }
void allocatedNumber(int n) { delete[] new T[n]{T(use(T(1)))}; }

template <class F> void run(const char *name, F f) {
  for (int i = 1, is_done = 0; !is_done; ++i) {
    printf("\n%s %d: ", name, i);
    fuse = i;
    try {
      f();
      is_done = 1;
    } catch (int e) {
      printf("caught %d", e);
    }
  }
}
int main() {
  run("filled", filled);
  run("filledNested", filledNested);
  run("filledPart", filledPart);
  run("allocated", allocated);
  run("allocatedNumber", [] { allocatedNumber(2); });
}
