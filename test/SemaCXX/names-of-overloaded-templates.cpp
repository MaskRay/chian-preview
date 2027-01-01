// RUN: %S/Inputs/verify.py %s -std=c++20
// A function that is overloaded with a template is no single function where the context gives no type.
int f(int);
template <class T> int f(T *);
template <class T> int g(T);
struct S {
  static int m(int);
  template <class T> static int m(T *);
};
template <class T> int value(T);         // expected-note 0+ {{}}
template <class R> int result(R (*)(int)); // expected-note 0+ {{}}
int pointer(int (*)(int));

decltype(f) *a;          // expected-error {{overloaded}}
auto b = f;              // expected-error {{}}
auto c = &f;             // expected-error {{}}
decltype(S::m) *d;       // expected-error {{overloaded}}
bool e = f;              // expected-error {{}}
int h = value(f);        // expected-error {{no matching function}}
int i = result(f);       // expected-error {{no matching function}}
auto j = f<int>;
auto k = g<int>;
decltype(g<int>) *l = f;
bool m = f<int>;
int n = value(f<int>) + pointer(f) + pointer(S::m);
int (*o)(int *) = &f;

template <class T>
concept Single = requires { sizeof(&T::m); };
struct One {
  static int m(int);
};
static_assert(Single<One> && !Single<S>);

// reinterpret_cast is not among the contexts of [over.over] whose type selects a function.
namespace reinterpreted {
void f(int), f(long), one(int);
template <class T> void t(T);
struct S { void f(int), f(long); };
auto a = reinterpret_cast<void (*)(int)>(f);         // expected-error {{reinterpret_cast cannot resolve overloaded function 'f'}}
auto b = reinterpret_cast<void (*)(int)>(&f);        // expected-error {{reinterpret_cast cannot resolve overloaded function 'f'}}
auto c = reinterpret_cast<void (*)(int)>(t);         // expected-error {{reinterpret_cast cannot resolve overloaded function 't'}}
auto d = reinterpret_cast<void (S::*)(int)>(&S::f);  // expected-error {{reinterpret_cast cannot resolve overloaded function 'f'}}
auto e = reinterpret_cast<void (*)(char)>(one);
auto g = reinterpret_cast<void (*)(char)>(&t<int>);
auto h = (void (*)(int))f;
auto i = static_cast<void (*)(int)>(&f);
template <class T> concept Reinterprets = requires { reinterpret_cast<void (*)(T)>(f); };
template <class T> concept Casts = requires { (void (*)(T))f; };
static_assert(!Reinterprets<int> && Casts<int> && !Casts<char>);
} // namespace reinterpreted
