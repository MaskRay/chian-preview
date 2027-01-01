// The object in front of a static member function is evaluated, also if the function is not called.
// RUN: env CXXFLAGS=-std=c++17 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct A {
  static int f() { return 7; }
  static int o(int) { return 8; }
  static int o(long) { return 9; }
  ~A() { printf("~ "); }
};
A make() { printf("make "); return A(); }
A *get() { printf("get "); return nullptr; }
void pointer(int (*f)()) { printf("%d ", f()); }
void reference(int (&f)()) { printf("%d ", f()); }
template <class T> void dependent(T *(*get)()) { get()->f; pointer(get()->T::f); printf("%d\n", T(*new T).f()); }
int main() {
  make().f;
  get()->A::f;
  printf("discarded\n");
  int (*a)() = make().f, (*b)() = &get()->f;
  int (&c)() = make().f;
  auto d = get()->f;
  printf("%d %d %d %d\n", a(), b(), c(), d());
  pointer(make().f);
  reference(get()->f);
  printf("%d %d %d\n", (*make().f)(), (make().f)(), get()->o(1L));
  if (make().f)
    printf("%d\n", get()->f == A::f);
  A object;
  pointer(object.f);
  static_assert(sizeof(get()->f()) == sizeof(int) && noexcept(object.f));
  dependent<A>(get);
}
