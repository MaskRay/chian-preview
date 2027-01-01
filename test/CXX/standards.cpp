// RUN: env CXXFLAGS=-std=c++11 %S/Inputs/compare.sh %s %t output
// RUN: env CXXFLAGS=-std=c++14 %S/Inputs/compare.sh %s %t output
// RUN: env CXXFLAGS=-std=c++23 %S/Inputs/compare.sh %s %t output
// A spliced line is no comment, also if white space follows the backslash: ??= is # in this string.
// RUN: printf 'const char s[] = "a\\ \n // ?\077=";\nint main() { return sizeof(s) - 7; }\n' > %t.blank.cpp
// RUN: printf 'const char s[] = "a\\\r\n // ?\077=";\nint main() { return sizeof(s) - 7; }\n' > %t.crlf.cpp
// RUN: lamvil++ -std=c++14 -w %t.blank.cpp -o %t.blank && %t.blank
// RUN: lamvil++ -std=c++14 -w %t.crlf.cpp -o %t.crlf && %t.crlf
// What depends on the standard, and what no standard has.
// With trigraphs, those in a line comment still change nothing (why??) ??=
/* Nor do those in other comments (why???), "also if the comment ends
   lines later ??= ??( */
const char *raw_trigraphs = R"x(??=)x";
extern "C" int printf(const char *, ...);
#define SHOW(x) printf("%s: %d\n", #x, int(x))

int pointer(void *) { return 1; }
int pointer(...) { return 2; }
struct Zero {
  static const int member = 0;
};
template <int N> int zero() { return pointer(N); }
void null_pointers() {
  const bool no = false;
  SHOW(pointer(0) + pointer((0)) + pointer(0L) + pointer(__null));
  SHOW(pointer(no));
  SHOW(pointer(1 - 1));
  SHOW(pointer(Zero::member));
  SHOW(pointer((int)0) + pointer(int(0)) + pointer(static_cast<int>(0)) + pointer(+0));
  SHOW(zero<0>());
}

#if __cplusplus < 201703L
export template <class T> struct Exported {};
void increments() {
  bool b = false;
  SHOW(b++);
  SHOW(++b + b);
}
#else
void increments() {}
#endif

struct F {
  int v;
  F(int v) : v(v) {}
  F operator()(int a) const { return SHOW(v + a), F(v + a); }
};
void calls_like_declarations() {
  int i = 1;
  int(j)(2);
  F(i)(j)(3);
  F(i)(4)(5)(6);
}

struct Member {
  Member(int);
};
struct NoElements {
  NoElements() {}
  Member members[0];
};
void gnu() {
  static const void *labels[] = {&&first, &&second};
  const void **p = labels;
  goto **p++;
first:
  goto **p++;
second:
  SHOW(p - labels);
  SHOW(sizeof(NoElements));
  SHOW(__builtin_constant_p(&"text"[0]) + 2 * __builtin_constant_p(&"text"[1]) + 4 * __builtin_constant_p(L"wide"));
}

struct Empty {};
struct Empty1 : Empty {};
struct Empty2 : Empty {};
struct Twice : Empty1, Empty2 {};
struct Unnamed {
  int : 0;
};
struct AlsoUnnamed : Unnamed {
  int : 0;
};
struct Beginning : Empty {
  int : 0;
  Empty e;
};
void layouts() {
  SHOW(__is_standard_layout(Twice) + __is_standard_layout(AlsoUnnamed) + __is_standard_layout(Beginning));
  SHOW(__is_standard_layout(Empty2) + __is_standard_layout(Unnamed));
}

struct Constant {
  int v;
  constexpr Constant(int v) : v(v) {}
  constexpr int get() { return v; }
  constexpr int out(int);
  static constexpr int none();
  template <class T> constexpr T plus(T t) { return v + t; }
};
constexpr int Constant::out(int x) { return x * v; }
constexpr int Constant::none() { return 7; }
#if __cplusplus < 201402L
const Constant five(5);
#else
Constant five(5);
#endif
void constant_members() { SHOW(five.get() + five.out(2) + five.plus(1) + Constant::none()); }

template <class... T> struct List;
template <> struct List<> {};
template <class T, class... Rest> struct List<T, Rest...> : List<Rest...> {};
struct Lists : List<int, char>, List<char> {};
template <class... T> int length(const List<T...> &) { return sizeof...(T); }

struct Sized {
  int i;
  char c;
  Sized() {}
};
void newer() {
  int calls = 0, values[] = {1, 2, 3};
  for (int i : (void)++calls, values)
    SHOW(i + calls);
  SHOW(length(Lists()));
  SHOW(__datasizeof(Sized) + __datasizeof(int[3]));
  SHOW(sizeof(1zu) + sizeof(2z));
}

struct Throws {
  Throws() noexcept {}
  Throws(const Throws &) noexcept(false) {}
};
void takes(Throws) noexcept {}
void left_out() { SHOW(noexcept(takes(Throws())) + 2 * noexcept(Throws(Throws()))); }

#if __cplusplus >= 201402L
struct Autos {
  int member(auto x) { return x + 1; }
  static int plus(auto a, const auto &b) { return a + b; }
  auto pointer(auto (Autos::*p)(int) -> int) { return (this->*p)(1); }
  int out(auto x);
};
int Autos::out(auto x) { return x * 2; }
void autos() { SHOW(Autos().member(1) + Autos::plus(1, 2.5) + Autos().out(3)); }
#else
void autos() {}
#endif

struct Temporary {
  int values[2];
  Temporary(int i) { SHOW(values[0] = i), values[1] = i + 1; }
  ~Temporary() { SHOW(-values[0]); }
  const int (&get() const)[2] { return values; }
};
const Temporary &same(const Temporary &t) { return t; }
#if __cplusplus >= 202302L
struct Moved {
  Moved() {}
  Moved(Moved &&) { SHOW(1); }
  Moved(const Moved &) { SHOW(2); }
};
Moved by_reference(Moved &&m) { return m; }
Moved in_parentheses() {
  Moved m;
  return (m);
}
decltype(auto) name(Moved &&m) { return m; }
decltype(auto) value(Moved &&m) { return (m); }
auto &&automatic(Moved &&m) { return m; }
int converted(decltype(auto(0)) i = auto(42), int j = auto{1}) { return i + j; }
// Only the auto of the first parameter stands for a type.
int bounded(auto x[auto{2}], decltype(new auto(1)), int j = *new auto(3)) { return x[1] + j; }
void newest() {
  for (int i : same(Temporary(3)).get())
    SHOW(i);
  for (int c = 0; c < 2; ++c)
    for (int i : c ? same(Temporary(5)).get() : Temporary(7).get()) {
      SHOW(i);
      if (c)
        break;
    }
  by_reference(Moved()), in_parentheses();
  Moved &&(*f)(Moved &&) = value, &&(*g)(Moved &&) = automatic, &&(*h)(Moved &&) = name;
  SHOW(f && g && h);
  SHOW(converted());
  int two[] = {1, 2};
  SHOW(bounded(two, two));
}
#else
void newest() { SHOW(same(Temporary(1)).get()[1]); }
#endif

// Comparing a friend template with an earlier one reads the signature of that one, which here declares more friends
// than a table of them holds without growing.
#define F(n) friend void f##n(Lots) {}
#define F4(n) F(n##0) F(n##1) F(n##2) F(n##3)
#define F16(n) F4(n##0) F4(n##1) F4(n##2) F4(n##3)
#define F64(n) F16(n##0) F16(n##1) F16(n##2) F16(n##3)
template <class T> struct Lots { F64(0) F64(1) };
template <class T> struct Trait : Lots<T> {
  typedef int type;
};
template <class D> struct Op {
  template <class S> friend int mul(S s, typename Trait<D>::type, Op) { return s; }
};
void friends_while_comparing() {
  Op<char> a;
  Op<long> b;
  SHOW(mul(1, 2, a) + mul(3, 4, b));
}

// In a template, a parenthesized expression like a cast is first read as a type, with D::f as the name it declares.
template <class T, int N> struct Partial {
  static int f(int x) { return x; }
};
template <class T> struct Partial<T, 1> {
  static int f(int x) { return -x; }
};
typedef Partial<double, 2> OfPartial;
template <int> int parenthesized_call() { return (int(OfPartial::f(7)) - 1); }
// The declared name can go through a typedef of its class template.
template <class T> struct WithNested {
  struct Nested { static int number; };
};
template <class T> struct WithTypedef { typedef WithNested<T> Type; };
template <class T> int WithTypedef<T>::Type::Nested::number = 42;

// Before C++17 the members have no definition, which reading their addresses does not need.
int referred = 7;
struct Addresses {
  static constexpr const char *text = "addresses";
  static constexpr int *object = &referred;
};
template <class T> const char *text_of() { return T::text; }
void addresses() {
  SHOW(Addresses::text[0] + *Addresses::object);
  SHOW(text_of<Addresses>() == Addresses::text);
}

int main() {
  null_pointers(), increments(), calls_like_declarations(), gnu(), layouts(), constant_members(), newer();
  left_out(), autos(), newest(), friends_while_comparing();
  SHOW(parenthesized_call<0>());
  SHOW(WithNested<int>::Nested::number);
  addresses();
}
