// decltype(auto) from p->s is the type of the static member s, not a reference to it.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct S {
  static int s;
  static int &r;
  static const int c = 3;
  template <class T> static T v;
};
int S::s = 1;
int &S::r = S::s;
template <class T> T S::v = 2;
S *get() { static S s; printf("get "); return &s; }
template <class T> decltype(auto) member(T *p) { return p->s; }
template <class T> decltype(auto) object(T *p) { return (p->s); }
int main() {
  decltype(auto) a = get()->s;
  a = 5;
  printf("%d\n", S::s);
  decltype(auto) b = get()->v<int>;
  b = 6;
  printf("%d\n", S::v<int>);
  decltype(auto) c = get()->r;
  c = 7;
  printf("%d\n", S::s);
  decltype(auto) d = (0, get()->s);
  d = 8;
  printf("%d\n", S::s);
  static_assert(__is_same(decltype(member(get())), int) && __is_same(decltype(object(get())), int &));
  decltype(auto) e = get()->c;
  static_assert(__is_same(decltype(e), const int));
  object(get()) = member(get()) + 1;
  printf("%d\n", S::s);
}
