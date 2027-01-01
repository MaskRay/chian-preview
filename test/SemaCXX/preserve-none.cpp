// RUN: %S/Inputs/verify.py %s -std=c++20
// The calling convention of attribute preserve_none is a part of the type of a function.
#define PN __attribute__((preserve_none))
template <class A, class B> constexpr bool same = false;
template <class A> constexpr bool same<A, A> = true;

// Pointers and arrays pass it on to the function that they lead to, but a function keeps it for itself.
PN int f(int);
int (*PN a)(int) = f;
PN int (*b[])(int) = {f, f};
[[clang::preserve_none]] int g(int);
[[gnu::preserve_none]] int plain(int);
PN int (*result(int))(int);
static_assert(same<decltype(f), int PN(int)> && !same<decltype(f), int(int)> && same<decltype(f), decltype(g)>);
static_assert(same<decltype(a), decltype(&f)> && same<decltype(b), int (PN *[2])(int)>);
static_assert(same<decltype(plain), int(int)> && same<decltype(result(1)), int (*)(int)>);

// Later declarations have it from the first.
int f(int);
static_assert(same<decltype(&f), int (PN *)(int)>);
template <class T> PN T t(T);
template <> int t(int);
static_assert(same<decltype(&t<int>), decltype(a)> && same<decltype(&t<long>), long (PN *)(long)>);

template <class R> int deduce(R (*)(int));
template <class R> long deduce(R (PN *)(int));
static_assert(same<decltype(deduce(f)), long> && same<decltype(deduce(plain)), int>);

struct S {
  PN virtual void m() const noexcept;
  PN operator int *();
};
static_assert(same<decltype(&S::m), void (PN S::*)() const noexcept>);
struct T : S {
  PN void m() const noexcept;
};

int (*no_attribute)(int) = f; // expected-error {{cannot initialize a variable of type 'int (*)(int)'}}
int (PN *with_attribute)(int) = plain; // expected-error {{cannot initialize a variable of type}}
bool is_same_function = a == result(1); // expected-error {{comparison of distinct pointer types}}
template <class T> T u(T);
template <> PN int u(int); // expected-error {{function declared 'preserve_none' here was previously declared without calling convention}}
PN int plain(int); // expected-error {{function declared 'preserve_none' here was previously declared without calling convention}}
void block() {
  PN int plain(int); // expected-error {{function declared 'preserve_none' here was previously declared without calling convention}}
}
struct V : S {
  void m() const noexcept; // expected-error {{virtual function 'm' has different calling convention attributes}}
};
int tail(int x) {
  if (x)
    [[clang::musttail]] return f(x); // expected-error {{cannot perform a tail call to function 'f' because it uses an incompatible calling convention}}
  [[clang::musttail]] return plain(x);
}
PN int preserving_tail(int x) {
  if (x)
    [[clang::musttail]] return plain(x); // expected-error {{cannot perform a tail call to function 'plain' because it uses an incompatible calling convention}}
  if (x > 1)
    [[clang::musttail]] return a(x);
  [[clang::musttail]] return f(x);
}
