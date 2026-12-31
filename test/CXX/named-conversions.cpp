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

// Behind "operator" of a definition outside of the class, its template parameters are visible as well as the class.
namespace outside {
template <class T> struct Box { T value; using type = T; };
template <class T, class U> struct Pair { T first; U second; };
template <class T> struct Source {
  struct Inner { int value; };
  T value;
  operator Inner();
  operator typename Box<T>::type *();
  template <class U> operator Box<U>();
  template <class U> requires (sizeof(U) == 2) operator Box<U>();
  template <class... U> operator Pair<U...>();
  template <class U> struct Nested {
    template <class V> operator Pair<U, Box<V>>();
  };
};
template <class V> Source<V>::operator Inner() { return {value + 1}; }
template <class V> Source<V>::operator typename Box<V>::type *() { return &value; }
template <class T> template <class V> Source<T>::operator Box<V>() { return {V(value + 2)}; }
template <class T> template <class V> requires (sizeof(V) == 2) Source<T>::operator Box<V>() { return {V(value + 3)}; }
template <class T> template <class... V> Source<T>::operator Pair<V...>() { return {V(value + sizeof(V))...}; }
template <class T> template <class U> template <class V> Source<T>::Nested<U>::operator Pair<U, Box<V>>() {
  return {U(sizeof(V)), {V(sizeof(U))}};
}
template <> template <> Source<int>::operator Box<char>() { return {'!'}; }
void test() {
  Source<int> s{10};
  Source<int>::Inner inner = s;
  int *pointer = s;
  Box<long> box = s;
  Box<short> constrained = s;
  Box<char> specialized = s;
  Pair<int, char> pair = s;
  Pair<short, Box<int>> nested = Source<int>::Nested<short>();
  printf("%d %d %ld %d %c %d %d %d %d\n", inner.value, *pointer, box.value, constrained.value, specialized.value,
         pair.first, pair.second, nested.first, nested.second.value);
}
} // namespace outside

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

// A conversion function comes before a temporary; other casts to references reinterpret.
namespace to_references {
struct Value {
  int n;
  Value(int n) : n(n) {}
};
struct Source {
  Value value = 7;
  operator int() const { return 1; }
  explicit operator Value() const { return 2; }
};
struct Other {
  int n = 5;
};
void test() {
  Source s;
  Other o;
  printf("%d %d %d %d\n", static_cast<Value &&>(s).n, ((Value &&)s).n, ((Value &&)o).n, static_cast<Value &&>(3).n);
}
} // namespace to_references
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
  outside::test();
  specialized::test();
  to_references::test();
}
