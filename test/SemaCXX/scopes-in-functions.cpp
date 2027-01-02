// What a function declares has no scope in front.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct S {
  static const int a;
  static int b;
  static int operator+; // expected-error {{'operator+' cannot be the name of a variable or data member}}
  void m();
};
namespace n {
extern int v;
void h();
}
int global;
void f() {
  const int S::a = 5;        // expected-error {{definition or redeclaration of 'a' not allowed inside a function}}
  int S::b, x = 1, *p = &x;  // expected-error {{definition or redeclaration of 'b' not allowed inside a function}}
  x = *p;
  extern int n::v;           // expected-error {{definition or redeclaration of 'v' not allowed inside a function}}
  void n::h();               // expected-error {{definition or redeclaration of 'h' not allowed inside a function}}
  void S::m();               // expected-error {{definition or redeclaration of 'm' not allowed inside a function}}
  int ::global;              // expected-error {{definition or redeclaration of 'global' cannot name the global scope}}
  for (int S::b = 3; x;)     // expected-error {{definition or redeclaration of 'b' not allowed inside a function}}
    ;
  int list[2];
  for (int S::b : list)      // expected-error {{definition or redeclaration of 'b' not allowed inside a function}}
    ;
  void n::h() {}             // expected-error {{function definition is not allowed here}}
  int operator-, y;          // expected-error {{'operator-' cannot be the name of a variable or data member}}
  y = 2;
}
void g(int S::b);            // expected-error {{parameter declarator cannot be qualified}}
void h() {
  try {
  } catch (int S::b) {       // expected-error {{exception declarator cannot be qualified}}
  }
}
// The definitions are still to come.
const int S::a = 3;
static_assert(S::a == 3);
int S::b = S::a;
int n::v = S::b;
void S::m() { S::b = 2; }
struct WithEnum { enum Kind { kind }; WithEnum(Kind); };
void declaresEnumerator() { WithEnum(WithEnum::kind); } // expected-error {{definition or redeclaration of 'kind' not allowed inside a function}}
// A parameter has no template arguments either, so that this converts the value of a variable.
template <class T> constexpr int ofTemplate = 3;
constexpr int converted(int(ofTemplate<char>));
static_assert(converted == 3);
struct WithParameter { void f(int(ofTemplate<char>)); }; // expected-error {{parameter name cannot have template arguments}}
