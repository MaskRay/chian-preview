// Which template a name means: overloads, substitution that fails, friends, aliases.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
namespace c1 {
// Specializations.
template <class T> struct Name { static const char *get() { return "?"; } };
template <> struct Name<int> { static const char *get() { return "int"; } };
template <class T> struct Name<T *> { static const char *get() { return "pointer"; } };
template <class T, int N> struct Name<T[N]> { static const char *get() { return "array"; } };
template <class R, class... A> struct Name<R(A...)> { static const char *get() { return "function"; } };
template <> const char *Name<char>::get() { return "char"; }
template <class T> T zero() { return T(); }
template <> int zero<int>() { return 42; }
template <> inline char zero() { return 'z'; }
// Aliases, variables.
template <class T> using Ptr = T *;
template <class T> constexpr int size_of = sizeof(T);
template <class T> constexpr int size_of<T &> = 77;
template <class T> T global = T(5);
template <bool B, class T = void> struct enable_if {};
template <class T> struct enable_if<true, T> { typedef T type; };
template <bool B, class T = void> using enable_if_t = typename enable_if<B, T>::type;
template <class T, class U> constexpr bool is_same_v = false;
template <class T> constexpr bool is_same_v<T, T> = true;
// Members that are templates.
struct Host {
  int base = 10;
  template <class T> T add(T t) { return t + base; }
  template <class T> Host &operator<<(const T &t) { base += t; return *this; }
  template <class T> operator T *() const { return nullptr; }
  template <class T> struct In { T t; };
};
template <class T> struct Outer {
  template <class U> U conv(T t);
  template <class U> static U make() { return U(sizeof(T)); }
};
template <class T> template <class U> U Outer<T>::conv(T t) { return U(t) + 1; }
// Friends and operators.
template <class T> class Vec {
  T x, y;
public:
  Vec(T x, T y) : x(x), y(y) {}
  friend Vec operator+(const Vec &a, const Vec &b) { return Vec(a.x + b.x, a.y + b.y); }
  template <class U> friend U dot(const Vec<U> &, const Vec<U> &);
};
template <class U> U dot(const Vec<U> &a, const Vec<U> &b) { return a.x * b.x + a.y * b.y; }
// Template template parameters, recursion.
template <class T> struct Holder { T t; Holder(T t) : t(t) {} };
template <template <class> class C, class T> T unwrap(C<T> c) { return c.t; }
template <int N> struct Fact { enum { value = N * Fact<N - 1>::value }; };
template <> struct Fact<0> { enum { value = 1 }; };
template <class T> struct Base { int v; void setv(int x) { v = x; } typedef T value_type; };
template <class T> struct Derived : Base<T> {
  typename Base<T>::value_type get() { this->setv(8); return this->v + Base<T>::v; }
};
template <class T> int base_of(Base<T> *) { return sizeof(T); }
template <class T> auto deduced(T t) { if constexpr (sizeof(T) == 1) return t; else return t.nothing; }
int run() {
  printf("%s %s %s %s %s %s\n", Name<int>::get(), Name<char>::get(), Name<long>::get(), Name<int *>::get(),
         Name<int[3]>::get(), Name<int(char, long)>::get());
  printf("%d %c %g\n", zero<int>(), zero<char>(), zero<double>());
  int i = 3;
  Ptr<int> p = &i;
  global<int> += *p;
  printf("%d %d %d %g\n", size_of<short>, size_of<int &>, global<int>, global<double>);
  Host h;
  h << 1 << 2.0;
  char *q = h;
  Host::In<long> in = {4};
  printf("%d %g %d %d\n", h.add(1), h.add(0.5), q == nullptr, (int)in.t);
  Outer<int> o;
  printf("%g %d\n", o.conv<double>(3), Outer<double>::make<int>());
  Vec<int> a(1, 2), b(3, 4);
  printf("%d\n", dot(a + b, b));
  printf("%d %d\n", unwrap(Holder<int>(9)), (int)Fact<5>::value);
  Derived<short> d;
  printf("%d %d\n", d.get(), base_of(&d));
  printf("%d %c\n", 42, deduced('x'));
  return 0;
}
}
// Explicit arguments of several templates: each takes them for its own parameters, and one for a reference binds the
// variable that is named.
namespace references {
struct Three { char d[3]; };
static constexpr auto name = Three();
Three other[2];
int variable = 4;
int twice(int x) { return 2 * x; }
struct R {
  template <int I> int get() const { return I; }
  template <class T> int get() const { return 100; }
  template <const auto &O> int get() const { return 200 + int(sizeof O); }
};
template <int I> int g() { return I; }
template <const int &O> int g() { return 300 + O; }
template <int (&F)(int)> int h() { return F(7); }
template <int I> int h() { return I; }
template <class T> int dependent(T r) { return r.template get<name>() + r.template get<2>(); }
void run() {
  R r;
  printf("%d %d %d %d %d\n", r.get<name>(), r.get<other>(), r.get<variable>(), r.get<5>(), r.get<int>());
  printf("%d %d %d %d\n", g<variable>(), g<2>(), h<twice>(), dependent(r));
}
}
// An array bound or an argument that is only the name of a parameter has its type, which says what can be deduced from
// it. The first "char[N]" does not give it to the second.
namespace bound_types {
template <class T> struct Sized {};
template <unsigned long N> struct Sized<char[N]> {};
Sized<char[2]> sized;
template <class T> struct Name { static const int v = 0; };
template <int N> struct Name<char[N]> { static const int v = 1; };
template <class T, int N> struct Name<T[N]> { static const int v = 2; };
template <auto V> struct Value {};
template <unsigned long N> void take(Value<N>) {}
template <class T> struct Which { static const int v = 0; };
template <int N> struct Which<Value<N>> { static const int v = 3; };
template <auto N> struct Which<Value<N>> { static const int v = 4; };
// "int N" takes no unsigned long from Value<auto>.
void run() { take(Value<2ul>()); printf("%d %d %d\n", Name<char[3]>::v, Which<Value<3>>::v, Which<Value<3ul>>::v); }
}
int main() { printf("%d\n", c1::run()); references::run(); bound_types::run(); }
