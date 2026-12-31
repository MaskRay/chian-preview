// Types that are new in C23, or that only C++ has had: nullptr_t, auto, typeof_unqual, enumerations with a fixed type.
// RUN: %S/Inputs/verify.py %s -std=c23
typedef typeof(nullptr) nullptr_t;
static_assert(nullptr == 0 && 0 == nullptr && !(nullptr != nullptr) && nullptr == (void *)0);
void null(nullptr_t n, int *p, int i) {
  n = 0, n = (nullptr_t)0, n = (nullptr_t)(void *)0, p = (int *)n, i = (bool)n, i = p != n;
  n < n;            // expected-error {{invalid operands to binary expression}}
  p < n;            // expected-error {{invalid operands to binary expression}}
  n == 1;           // expected-error {{invalid operands to binary expression}}
  i = (int)n;       // expected-error {{cannot cast an object of type}}
  n = (nullptr_t)p; // expected-error {{cannot cast an object of type}}
}

_Atomic int atomic, atomics[3];
typeof_unqual(atomic) plain;
typeof_unqual(const _Atomic int) plain2;
typeof_unqual(atomics) same;
static_assert(_Generic(&plain, int *: 1) && _Generic(&plain2, int *: 1) && _Generic(&same, _Atomic int (*)[3]: 1));
struct Bits { int b : 3; } s;
typeof(s.b) bits;       // expected-error {{invalid application of 'typeof' to bit-field}}
typeof(+s.b) promoted;
int size = alignof(s.b); // expected-error {{invalid application of 'alignof' to bit-field}}

auto a = 1;
auto a1, a2 = 1;      // expected-error {{requires an initializer}}
void prototype(auto); // expected-error {{'auto' not allowed in function prototype}}

enum Small : unsigned char { s1 = 255, s2 = -1, s3 = -128 };
static_assert(s2 == 255 && s3 == 128);
enum Large : unsigned long { l1 = -1 };
static_assert(l1 == ~0ul);
enum E1 : unsigned char { e1 = 256 };   // expected-error {{enumerator value is not representable in the underlying type 'unsigned char'}}
enum E2 : signed char { e2 = 127, e3 }; // expected-error {{enumerator value 128 is not representable in the underlying type 'signed char'}}
enum E3 : unsigned char { e4 = -129 };  // expected-error {{enumerator value is not representable in the underlying type 'unsigned char'}}
enum E4 : bool { e5, e6, e7 };          // expected-error {{enumerator value 2 is not representable in the underlying type}}

int separated = 0x1'f + 0b1'0 + 1'0 + 0'7;
double separated2 = 1'0.0'1e1'0;
int digits1 = 1'e1;    // expected-error {{digit separator cannot appear at end of digit sequence}}
int digits2 = 1'u;     // expected-error {{digit separator cannot appear at end of digit sequence}}
double digits3 = 1.'0; // expected-error {{digit separator cannot appear at start of digit sequence}}
