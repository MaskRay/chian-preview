// RUN: %S/Inputs/verify.py %s -std=c++20
// &f is a pointer, to which no reference to a function binds.
int one(int);
int set(int);
int set(long);
template <class T> T temp(T);
struct S {
  static int one(int);
  static int set(int);
  static int set(long);
};
void lvalue(int (&)(int));
void rvalue(int (&&)(int));
void pointer(int (*const &)(int));
template <int (&)(int)> struct Arg {};

void refused() {
  lvalue(&one);     // expected-error {{no matching function}}
  lvalue(&set);     // expected-error {{no matching function}}
  lvalue(&temp);    // expected-error {{no matching function}}
  lvalue(&S::one);  // expected-error {{no matching function}}
  lvalue(&S::set);  // expected-error {{no matching function}}
  rvalue(&set);     // expected-error {{no matching function}}
  int (&a)(int) = &one; // expected-error {{cannot bind to a temporary}}
  int (&b)(int) = &set; // expected-error {{cannot bind to a temporary}}
  (void)static_cast<int (&)(int)>(&set); // expected-error {{int (}}
  Arg<&set> c; // expected-error {{int (}}
}

void accepted() {
  lvalue(one), lvalue(set), lvalue((set)), lvalue(temp), lvalue(*one), lvalue(*&one), lvalue(S::one), lvalue(S::set);
  rvalue(one), rvalue(set);
  pointer(one), pointer(set), pointer(&one), pointer(&set), pointer(&temp), pointer(&S::set);
  int (&a)(int) = set, (&&b)(int) = set, (*&&c)(int) = &set;
  Arg<set> d;
}

template <class T> int which(const T &&);
char which(int (&)(int));
static_assert(sizeof(which(&one)) == 4 && sizeof(which(one)) == 1);

// No function is a temporary that a list could initialize.
namespace lists {
using F = int(int);
F &&empty{}; // expected-error {{illegal initializer type}}
F &&returned() { return {}; } // expected-error {{illegal initializer type}}
int known(int);
F &&one{known}, &two = {known};
template <class T> concept Listed = requires { T{}; };
static_assert(!Listed<F> && !Listed<F &&> && !Listed<F &> && Listed<int &&>);
} // namespace lists
