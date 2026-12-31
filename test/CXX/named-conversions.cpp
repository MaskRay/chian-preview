// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// "operator T" names the functions to this type, not others; members that are defaulted later are ordinary functions.
extern "C" int printf(const char *, ...);

struct I {
  int one = 1, *p = &one, **pp = &p;
  operator int **() { return pp; }
  operator int *&() { return p; }
  operator int() & { return 10; }
  operator int() const & { return 20; }
  operator int() && { return 30; }
  template <class T> operator T *() const { return nullptr; }
};

struct X {
  int value = 5;
  operator int() { return value; }
  operator X *() { return this; }
};
struct Y {
  int other = 6;
  operator Y *() { return this; }
};
template <class... T> struct Both : private T... {
  using T::operator T *...;
};

struct Later {
  int x = 3, y;
  Later();
  Later(const Later &);
  Later &operator=(const Later &);
  ~Later();
};
Later::Later() = default;
Later::Later(const Later &) = default;
Later &Later::operator=(const Later &) = default;
Later::~Later() = default;

int sum() {
  extern int numbers[3];
  return numbers[0] + sizeof(numbers) / sizeof(int);
}
int numbers[3] = {7, 8, 9};

// A specialization or an instantiation is that of the function to this type, not of the first one.
namespace specialized {
template <class T> struct Source {
  operator int() { return 1; }
  operator long() { return 2; }
  template <class U> operator U *() { return nullptr; }
};
int value;
template <> Source<int>::operator long() { return 3; }
template <> template <> Source<int>::operator int *() { return &value; }
template Source<char>::operator long();
void test() {
  Source<int> s;
  Source<char> t;
  printf("%d %ld %d %d %d %ld\n", int(s), long(s), static_cast<int *>(s) == &value, static_cast<char *>(s) == nullptr,
         int(t), long(t));
}
} // namespace specialized

int main() {
  I i;
  const I c;
  int two = 2;
  i.operator int *&() = &two;
  printf("%d %d %d\n", **i.operator int **(), *i.operator int *&(), c.operator long *() == nullptr);
  printf("%d %d %d\n", i.operator int(), c.operator int(), I().operator int());
  Both<X, Y> b;
  X *x = b;
  printf("%d %d\n", x->value, b.operator Y *()->other);
  Later l;
  l.y = 4;
  Later m = l;
  m.x++;
  l = m;
  printf("%d %d %d\n", l.x, l.y, sum());
  specialized::test();
}
