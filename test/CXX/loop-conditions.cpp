// for (...; T t = x; step): the object lives until the step is done, also after a continue.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct T {
  int i;
  T(int i) : i(i) { printf("+%d ", i); }
  T(const T &) = delete;
  ~T() { printf("-%d ", i); }
  operator bool() const { return i > 0; }
};
int main() {
  for (int i = 5; T t = T(i); --i, printf("step%d ", t.i)) {
    if (i == 4)
      continue;
    if (i == 2)
      break;
    T u(100);
    for (int j = 0; j < 3; ++j) {
      if (j == 1)
        continue;
      printf("j%d ", j);
    }
    if (i == 3)
      continue;
    auto l = [&] {
      for (int k = 0; k < 2; ++k) {
        if (!k)
          continue;
        printf("k%d ", k);
      }
    };
    l();
    printf("body%d ", i);
  }
  printf("\n");
}
