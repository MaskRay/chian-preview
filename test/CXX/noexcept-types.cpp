// RUN: env CXXFLAGS=-std=c++14 %S/Inputs/compare.sh %s %t
// RUN: env CXXFLAGS="-std=c++14 -DDYNAMIC" LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t
// noexcept is not a part of the type before C++17, nor of the mangled name.
extern "C" int printf(const char *, ...);
template <class A, class B> struct Same {
  enum { value = 0 };
};
template <class A> struct Same<A, A> {
  enum { value = 1 };
};
template <class T> struct Result;
template <class R> struct Result<R (*)()> {
  enum { size = sizeof(R) };
};
void h(void (*p)() noexcept) { p(); }
void plain() noexcept { printf("plain\n"); }
void throwing() { throw 1; }
int number() noexcept { return 7; }
struct S {
  void m() noexcept { printf("m\n"); }
};
template <void (S::*M)()> void callMember(S &s) { (s.*M)(); }
template <class T> void call(T f) { printf("%d %s\n", noexcept(f()), __PRETTY_FUNCTION__), f(); }
int (*pointer)() noexcept = number;

int main() {
  S s;
  h(plain), callMember<&S::m>(s), call(plain);
  printf("%d %d\n", Same<void (*)(), void (*)() noexcept>::value, Result<decltype(+pointer)>::size);
  printf("%d %d %d\n", noexcept(pointer()), noexcept(plain()), noexcept(throwing()));
  void (*any)() = plain;
  any = throwing;
  try {
    any();
  } catch (int e) {
    printf("%d\n", e);
  }
  return pointer() - 7;
}
#ifdef DYNAMIC
// Before C++20 only a definition is wrong.
template <class T> struct Declared {
  virtual constexpr T f(T);
};
// Only an operator delete without any specification throws nothing.
struct Dynamic {
  void operator delete(void *) throw(int);
  void operator delete[](void *);
};
static_assert(!noexcept(delete (Dynamic *)nullptr) && noexcept(delete[] (Dynamic *)nullptr), "");
#endif
