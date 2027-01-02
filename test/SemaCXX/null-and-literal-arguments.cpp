// RUN: %S/Inputs/verify.py %s -std=c++11
// RUN: %S/Inputs/verify.py %s -std=c++20
// A converted constant expression makes no null pointer of an integer ([expr.const]).
struct S {};
template <int *> struct Pointer {};
template <int S::*> struct Member {};
Pointer<nullptr> null;
Pointer<(int *)0> cast;
Pointer<0> zero; // expected-error {{int *}}
Member<nullptr> null_member;
Member<0> zero_member; // expected-error {{int S::*}}
template <int *> char choose(int);
template <int> int choose(int);
static_assert(sizeof(choose<0>(0)) == sizeof(int), "");
template <class T, T *P = 0> struct Default {}; // expected-error {{int *}}
Default<int> by_default; // expected-note 0+ {{}}
// [lex.ext]: the literal operator for a character takes exactly its type.
int operator""_c(char);
int operator""_w(wchar_t);
int operator""_16(char16_t);
int operator""_n(unsigned long long);
int c = 'a'_c, w = L'a'_w, u = u'a'_16;
int c2 = L'a'_c; // expected-error {{no matching literal operator}}
int w2 = 'a'_w; // expected-error {{no matching literal operator}}
int n2 = 'a'_n; // expected-error {{no matching literal operator}}
// A declaration of an explicit instantiation needs the definition of the class, too.
template <class T> struct Undefined;
extern template struct Undefined<int>; // expected-error {{explicit instantiation of undefined template 'Undefined<int>'}}
template <class T> struct Outer { struct Undefined; struct Defined; };
template <class T> struct Outer<T>::Defined {};
extern template struct Outer<int>::Undefined; // expected-error {{explicit instantiation of undefined member class}}
extern template struct Outer<int>::Defined;

// The digits of a number have to be valid for any literal operator.
int operator""_i(unsigned long long);
int operator""_r(const char *);
int octal = 018_i;     // expected-error {{invalid digit '8' in octal constant}}
int raw = 09_r;        // expected-error {{invalid digit '9' in octal constant}}
int binary = 0b12_i;    // expected-error {{invalid digit '2' in binary constant}}
int exponent = 0x1.8_r; // expected-error {{hexadecimal floating literal requires an exponent}}
int valid = 018.5_r + 08e1_r + 0x1.8p0_r + 017_i + 0b11_i + 0x1f_i;
