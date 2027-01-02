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
// The name before "::" says in which class the function is found.
namespace qualified {
struct A {
  operator int() const { return 1; }
  virtual operator long() const { return 2; }
};
struct B : A {
  operator int() const { return 3; }
  operator long() const override { return 4; }
};
template <class T> struct W : T {
  operator int() const { return 5; }
  int get() const { return this->T::operator int() * 10 + int(T::operator long()); }
};
struct C : A {};
struct D : B, C {};
struct E : A {
  using A::operator int;
  using A::operator long;
  operator int() const { return 6; }
  operator long() { return 7; }
};
void test() {
  E e;
  const E ce;
  printf("%d %ld %ld ", e.operator int(), e.operator long(), ce.operator long());
  B b;
  W<B> w;
  D d;
  printf("%d %ld %d %d ", b.A::operator int(), b.A::operator long(), b.B::operator int(), b.operator int());
  printf("%d %d %d\n", w.get(), w.A::operator int(), d.C::operator int());
}
} // namespace qualified
// "operator T" with a template: the parameter is T itself, and a template hides the functions of bases.
namespace named_templates {
struct Base {
  operator int() const { return 1; }
};
int seven = 7;
template <class T> struct Give { static T get() { return 2; } };
template <class T> struct Give<T &> { static T &get() { return seven; } };
struct Derived : Base {
  template <class T> operator T() const { return Give<T>::get(); }
};
void test() {
  Derived d;
  const int &r = d.operator const int &();
  d.operator int &() = 8;
  printf("%d %d %d\n", r, d.operator int(), d.Base::operator int());
}
} // namespace named_templates
// Explicit functions for the value of a reference.
namespace references_to_numbers {
struct Explicit {
  explicit operator int() const { return 3; }
  explicit operator long &() const { static long value = 4; return value; }
};
void test() {
  printf("%d %ld\n", static_cast<int &&>(Explicit()), static_cast<const long &>(Explicit()));
}
} // namespace references_to_numbers
// A C-style cast of a constant object calls no function of others, it reinterprets.
namespace constant_objects {
struct Source {
  int value = 5;
  operator int &() { static int other = 6; return other; }
};
void test() {
  Source s;
  const Source &c = s;
  printf("%d %d\n", (int &)c, (int &)s);
}
} // namespace constant_objects
// Braces take the object that an explicit function refers to, as parentheses do.
namespace explicit_in_braces {
struct Value {
  int n;
  Value(int n) : n(n) {}
  Value(const Value &o) : n(o.n + 1) {}
};
Value value = 10;
struct Exact { explicit operator const Value &() const { return value; } };
struct Any { template <class T> explicit operator const T &() const { return value; } };
void test() {
  Value a{Exact()}, b{Any()}, c((Exact()));
  printf("%d %d %d\n", a.n, b.n, c.n);
}
} // namespace explicit_in_braces
// With other qualifiers, a function of the class does not hide what a using-declaration names.
namespace other_qualifiers {
struct A { operator long() const { return 1; } };
struct B : A { using A::operator long; operator long() { return 2; } };
void test() {
  B b;
  const B c{};
  long l = b, m = c;
  printf("%ld %ld %ld %ld\n", l, m, b.operator long(), c.operator long());
}
} // namespace other_qualifiers
// The best function counts, also if it returns a value that a temporary takes.
namespace values_and_references {
int number = 7;
struct S {
  operator int() { return 1; }
  operator int &&() const { return static_cast<int &&>(number); }
};
void test() {
  S s;
  const S c{};
  const int &r = s, &q = c;
  number++;
  printf("%d %d\n", r, q);
}
} // namespace values_and_references
// A using-declaration names a template only if no function has the type.
namespace named_type {
template <class T> T make() { return T(); }
struct A {
  template <class T> operator T() { printf("A::T "); return make<T>(); }
  operator unsigned() { printf("A::unsigned "); return 1; }
};
struct B : A {
  template <class T> operator T() const { printf("B::T "); return make<T>(); }
  using A::operator unsigned;
};
void test() {
  B b;
  int *p = b;
  unsigned u = b;
  printf("%d %u\n", p == nullptr, u);
}
} // namespace named_type
// One without a ref-qualifier hides those with one, and the other way round.
namespace corresponding {
struct A {
  operator long() { return 1; }
  operator int *() const & { return nullptr; }
  int f() { return 1; }
  template <class T> int g(T) { return 1; }
  int h() && { return 1; }
};
int two = 2;
struct B : A {
  using A::operator long;
  using A::operator int *;
  using A::f;
  using A::g;
  using A::h;
  operator long() & { return two; }
  operator int *() const { return &two; }
  int f() & { return two; }
  template <class T> int g(T) & { return two; }
  int h() & { return two; }
};
void test() {
  B b;
  long l = b;
  int *p = b;
  printf("%ld %d %d %d %d %d\n", l, *p, b.f(), b.g(0), b.h(), B().h());
}
} // namespace corresponding
// A reference binds to what a function gives, or to a temporary with the converted value.
namespace temporaries {
int i = 1;
double d = 2;
struct Reference { operator int &&() const { return static_cast<int &&>(i); } operator double &() { return d; } };
struct Copy { operator int() const { return 1; } operator int &() { return i; } };
struct Explicit { explicit operator int() { return 1; } operator double() const { return d; } };
int f(const int &r) { return r; }
int f(const char *) = delete;
int g(int &&r) { return r; }
void test() {
  Reference r;
  Copy c;
  Explicit e;
  int &&copied = c;
  i = 5;
  printf("%d ", g(static_cast<Reference &&>(r)));
  printf("%d %d %d\n", copied, static_cast<const int &>(e), static_cast<int &&>(e));
}
// For an rvalue reference no object is read, but an array becomes a pointer.
typedef int Array[2];
Array array = {3, 4};
struct Arrays { operator Array &() { return array; } };
struct Numbers { operator int &&() const { return static_cast<int &&>(i); } operator double &&() { return static_cast<double &&>(d); } };
int h(int &&r) { return r; }
void testRvalues() {
  int *&&p = Arrays();
  int &&r = Numbers();
  printf("%d %d %d %d\n", p == array, *static_cast<int *&&>(Arrays()), r, h(Numbers()));
}
} // namespace temporaries
// A specialization is that of the function of the class, not of the one that a using-declaration names.
namespace specialized_beside_using {
struct A { operator unsigned() { return 1; } };
template <class T> struct B : A {
  using A::operator unsigned;
  operator unsigned() { return 2; }
};
template <> B<int>::operator unsigned() { return 3; }
void test() {
  B<int> b;
  B<char> c;
  printf("%u %u\n", static_cast<unsigned>(b), static_cast<unsigned>(c));
}
} // namespace specialized_beside_using
// A constructor competes with the conversion functions for the temporary that a reference binds to.
namespace constructed_temporaries {
struct Any {
  int from;
  Any(int n) : from(n) {}
  template <class T> Any(T &&) : from(100) {}
};
struct Value { template <class T> operator T() const & { return T(1); } };
struct Constant {
  template <class T> operator const T &() const { static T t(2); return t; }
};
int f(const Any &a) { return a.from; }
int g(Any &&a) { return a.from; }
void test() {
  const Constant c;
  printf("%d %d %d\n", f(Value()), g(Value()), g(c));
}
} // namespace constructed_temporaries
// Functions of two bases that using-declarations name are members of the same class.
namespace two_bases {
struct A { int f(int) { return 1; } int g(int) & { return 1; } };
struct B { int f(int) const { return 2; } int g(int) const & { return 2; } };
struct C : A, B {
  using A::f, A::g;
  using B::f, B::g;
};
void test() {
  C c;
  const C d{};
  printf("%d %d %d %d\n", c.f(0), d.f(0), c.g(0), C().g(0));
}
} // namespace two_bases
// Constraints count for templates if one of them has no ref-qualifier.
namespace constraints_and_ref_qualifiers {
struct B { template <class T> operator T() const { return 3; } };
struct C { template <class T> operator T() const && requires(sizeof(T) > 1) { return 4; } };
struct D : B, C {};
struct E { operator int *() { return nullptr; } };
// The function of the class has a constraint, so that it does not hide the other one.
template <class T> struct F : E {
  static inline T value{};
  using E::operator int *;
  operator T *() && requires(sizeof(T) == 1) { return &value; }
};
void test() {
  int *p = F<int>();
  printf("%d %d %d\n", static_cast<int>(D()), static_cast<int>(static_cast<char>(D())), p == nullptr);
}
} // namespace constraints_and_ref_qualifiers
// Since C++17, only functions that return the class compete in a direct initialization.
namespace direct_copies {
struct Z { int n; };
Z z{1};
struct S {
  template <class T> operator T() const { return T{2}; }
  operator const Z &() const { return z; }
};
void test() {
  S s;
  Z a(s);
  printf("%d %d\n", a.n, static_cast<Z>(s).n);
}
} // namespace direct_copies
// The type is part of the name: functions with another one neither hide those of bases nor make them ambiguous.
namespace several_bases {
struct A { operator int() const { return 1; } };
struct B { operator long() const { return 2; } };
struct C : A, B {
  int f() { return operator long() * 10 + C::operator int(); }
};
struct D : C { operator char() const { return 3; } using C::operator long; };
template <class T> struct E : T { int f() { return T::operator long() * 10 + this->T::operator int(); } };
// The template of K hides the one that the using-declaration names.
template <int> struct Q { int i; };
struct J { template <int N> operator Q<N>() const { return {1}; } };
struct K : J { template <int N> operator Q<N>() const { return {2}; } using J::operator Q<1>; };
struct L : virtual K, virtual J {};
// The function of G hides that of its virtual base.
struct G : virtual A { operator int() const { return 4; } };
struct H : virtual A, G {};
struct I : G, virtual A { int f() { return operator int(); } };
void run() {
  D d;
  printf("%d\n", L().K::operator Q<2>().i);
  printf("%d %d %d\n", H().operator int(), H().H::operator int(), I().f());
  printf("%d %d %d %d %d\n", d.f(), int(d.C::operator long()), int(d.operator long()), d.operator int(), E<D>().f());
}
}
int main() {
  several_bases::run();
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
  qualified::test();
  named_templates::test();
  references_to_numbers::test();
  constant_objects::test();
  explicit_in_braces::test();
  other_qualifiers::test();
  values_and_references::test();
  named_type::test();
  corresponding::test();
  temporaries::test();
  temporaries::testRvalues();
  specialized_beside_using::test();
  constructed_temporaries::test();
  two_bases::test();
  constraints_and_ref_qualifiers::test();
  direct_copies::test();
}
