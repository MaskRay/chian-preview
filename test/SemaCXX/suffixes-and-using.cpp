// RUN: %S/Inputs/verify.py %s -std=c++20
// Suffixes of concatenated literals; what using-declarations bring into a class.
using size_t = decltype(sizeof(0));
constexpr const char *operator""_trim(const char *p, size_t n) {
  return *p == ' ' ? operator""_trim(p + 1, n - 1) : p;
}
constexpr const char *operator""_id(const char *p, size_t n) { return p; }
constexpr const char *a = "  a"_trim;
static_assert(a[0] == 'a');
constexpr const char *b = " "_id
                          "b";
static_assert(b[1] == 'b');
constexpr const char *c = " "
                          " "_trim
                          " c";
static_assert(c[0] == 'c');
constexpr const char *d = " "_trim
                          " c";
static_assert(d[0] == 'c');
constexpr const char *e = "foo"_id
                          "bar"
                          "baz"_id
                          "quux";
static_assert(e[9] == 'q');
static_assert(e[13] == 0);
constexpr size_t operator""_n(const char *p, size_t n) { return n; }
static_assert("ab"
              "c"_n
              "de" == 5);
struct B {
  template <class T> constexpr int f(T) { return 1; }
  constexpr int g(int) { return 1; }
  constexpr int h(...) { return 1; }
};
struct D : B {
  using B::f;
  using B::g;
  using B::h;
  template <class T> constexpr int f(T *) { return 2; }
  constexpr int g(char) { return 2; }
  constexpr int h(int) { return 2; }
};
static_assert(D().f(1) == 1 && D().f((int *)0) == 2 && D().g(1) == 1 && D().g('a') == 2 &&
              D().h(1) == 2 && D().h("") == 1);
template <class T>
concept E = sizeof(T) == 1;
struct B2 {
  template <E T> constexpr int foo() { return 0; }
  template <E T> constexpr int bar(T) { return 0; }
  constexpr int baz() { return 0; }
};
struct D2 : B2 {
  using B2::bar;
  using B2::baz;
  using B2::foo;
  template <class T> constexpr int foo() { return 1; }
  template <class T> constexpr int bar(T) { return 1; }
  constexpr int baz() { return 1; }
};
static_assert(D2().foo<char>() == 0);
static_assert(D2().foo<int>() == 1);
static_assert(D2().bar('a') == 0);
static_assert(D2().bar(1) == 1);
static_assert(D2().baz() == 1);
template <class T> void ff() {}
void uu() { ff<3>(); } // expected-error {{no matching function for call to 'ff}}
template <int I> void fi() {}
void ui(int n) {
  fi<int>(); // expected-error {{no matching function for call to 'fi}}
}

// The string behind "operator" is empty and has no prefix.
int operator""/**/ "" _e1(const char *);
int operator"a"_e2(const char *);   // expected-error {{string literal after 'operator'}}
int operator"" "a"_e3(const char *); // expected-error {{string literal after 'operator'}}
int operator L""_e4(const char *);  // expected-error {{string literal after 'operator'}}
int operator u8""_e5(const char *); // expected-error {{string literal after 'operator'}}
auto raw_16 = R"1234567890123456()1234567890123456";
auto raw_17 = R"12345678901234567()12345678901234567"; // expected-error 1+ {{}}
