// Extensions that are accepted elsewhere are errors in constraints and SFINAE.
// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
struct Pair {
  int a, b;
};
struct Nested {
  Pair p;
  int c;
};
struct FromString {
  FromString(int, char *);
};
struct Equal {
  int operator==(const Equal &) const;
};

template <class T> concept ElidesBraces = requires { T{.p = 1}; };
template <class T> concept Reorders = requires { T{.b = 1, .a = 2}; };
template <class T> concept Overrides = requires { T{.a = 1, .a = 2}; };
template <class T> concept HasTwoBraces = requires { T{{1}}; };
template <class T> concept TakesString = requires { T(1, "a"); };
template <class T> concept DeletesVoid = requires(T *p) { delete p; };
template <class T> concept IsUnequal = requires(T x) { x != x; };
static_assert(!ElidesBraces<Nested> && !Reorders<Pair> && !Overrides<Pair> && !HasTwoBraces<int>);
static_assert(!TakesString<FromString> && !DeletesVoid<void> && !IsUnequal<Equal>);

template <class T> auto select(int) -> decltype(T{.p = 1}, 1);
template <class T> char *select(...);
static_assert(__is_same(decltype(select<Nested>(0)), char *));

struct Base {
  virtual ~Base();
};
struct Derived : Base {};
template <class T> concept CastsToLValue = requires(T (&f)()) { dynamic_cast<Derived &>(f()); };
static_assert(CastsToLValue<Base &> && !CastsToLValue<Base> && !CastsToLValue<Base &&>);
template <class T> concept CastsToRValue = requires(T (&f)()) { dynamic_cast<Derived &&>(f()); };
static_assert(CastsToRValue<Base &> && CastsToRValue<Base> && CastsToRValue<Base &&>);
template <class T> concept ComparesToVoid = requires(T *f, void *p) { f == p; };
static_assert(ComparesToVoid<int> && !ComparesToVoid<int()>);
template <class T> concept HasEmptyArray = requires { sizeof(int[T(0)]); };
static_assert(!HasEmptyArray<int>);

void takeString(char *);
void function(Equal x, void *p) {
  (void)Nested{.p = 1};
  (void)Pair{.b = 1, .a = 2};
  (void)Pair{.a = 1, .a = 2};
  (void)int{{1}};
  (void)FromString(1, "a");
  delete p;
  (void)(x != x);
}

// Not in the immediate context: function bodies and default arguments.
auto lambda = [](auto x) {
  char *s = "a";
  Nested n{.c = 1, .p = {2, 3}};
  void *v = s;
  delete v;
  return x + n.c;
};
template <class T> int withDefaults(T, char * = "a", Nested = {.p = 1});
template <class T> struct Members {
  T *s = "a";
  Nested n = {.p = 1};
};
template <class T> concept Usable = requires(T x) {
  lambda(x);
  withDefaults(x);
  Members<T>();
};
static_assert(Usable<char>);

// Expressions that do not depend on template parameters.
template <class T> concept Independent = requires(T x, Equal y, void *p) {
  x;
  takeString("a");
  Nested{.p = 1};
  delete p;
  y != y;
  p == &function;
  sizeof(int[int(0)]);
};
static_assert(Independent<int>);
static_assert(requires { takeString("a"); });
