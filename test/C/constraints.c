// What a C program must not do, and GNU extensions beside it.
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=gnu17

// String literals for arrays.
char narrow[] = L"a"; // expected-error {{initializing char array with wide string literal}}
int wide[] = "ab"; // expected-error {{initializing wide char array with non-wide string literal}}
unsigned other[] = L"ab"; // expected-error {{initializing wide char array with incompatible wide string literal}}
float floats[] = "ab"; // expected-error {{array initializer must be an initializer list}}
_Bool flags[] = "ab"; // expected-error {{array initializer must be an initializer list}}
const unsigned char u8[] = "ab"; volatile int w[] = L"ab"; unsigned short u16[] = u"ab"; unsigned u32[] = U"ab";
enum E { A }; enum E enums[] = U"ab";
struct { char a[3]; int b[3]; } members = {"ab", L"cd"};

// Registers have no addresses.
void registers(register int param) {
  register int a[2], i;
  register struct { int n, a[2]; } s;
  register int (*p)[2];
  int *q = &i; // expected-error {{address of register variable requested}}
  q = &param; // expected-error {{address of register variable requested}}
  q = a; // expected-error {{address of register variable requested}}
  q = a + 1; // expected-error {{address of register variable requested}}
  q = &s.n; // expected-error {{address of register variable requested}}
  q = &s.a[1]; // expected-error {{address of register variable requested}}
  q = *p, q = &(*p)[1];
  i = sizeof a + s.a[1];
}

// Flexible array members.
struct Middle { int n; int a[]; int i; }; // expected-error {{flexible array member 'a' with type 'int[]' is not at the end of struct}}
struct End { int n; int a[]; }; union Any { int a[]; int i; };
struct Nested { struct End e; int i; };

// GNU: the last member needs no semicolon.
struct Open { int i, j } open = {1, 2};

// Brackets of parameters.
void brackets(int a[static 2][3], int b[const static 2], int c[restrict], void (*)(int[static 2]));
void inner(int (*a)[static 2]); // expected-error {{'static' used in non-outermost array type derivation}}
int outside[static 2]; // expected-error {{'static' used in array declarator outside of function prototype}}
int qualified[const 2]; // expected-error {{type qualifier used in array declarator outside of function prototype}}
int oldStyle(a) int a[static 2]; { return a[0]; }

void comma(int ...); // expected-error {{C requires a comma prior to the ellipsis in a variadic function type}}
_Thread_local void thread(void); // expected-error {{is only allowed on variable declarations}}

int generic(int x) {
  _Generic(x, int: 1, default: 2, default: 3); // expected-error {{duplicate default generic association}}
  _Generic(x, long: 1, long: 2, int: 3); // expected-error {{type 'long' in generic association compatible with previously specified type 'long'}}
  _Generic(x, int(*)[]: 1, int(*)[2]: 2, default: 3); // expected-error {{type 'int (*)[2]' in generic association compatible with previously specified type 'int (*)[]'}}
  return _Generic(x, int *: 1, int[2]: 2, default: 3);
}

struct Copied { int i; } source = {1};
struct Copied copy = source; // expected-error {{initializer element is not a compile-time constant}}

void countof(int a[2], struct Copied s) {
  _Countof(a); // expected-error {{'_Countof' requires an argument of array type; 'int *' invalid}}
  _Countof s; // expected-error {{'_Countof' requires an argument of array type; 'struct Copied' invalid}}
  _Countof(int[]); // expected-error {{invalid application of '_Countof' to an incomplete type 'int[]'}}
  _Countof(countof); // expected-error {{invalid application of '_Countof' to a function type}}
}

void operandNames(int i, int j) {
  __asm__("" : [a] "=r"(i) : [b] "r"(j), [a] "r"(j)); // expected-error {{duplicate use of asm operand name "a"}}
}

// A variable or a call in an operand that is not evaluated makes no null pointer constant.
#define IS_NULL(e) _Generic(1 ? &source : (void *)(e), struct Copied *: 1, void *: 0)
int nullConstants(int i) {
  _Static_assert(IS_NULL(0) && IS_NULL(0 && 1) && IS_NULL(0 || 0) && IS_NULL(1 ? 0 : 2) && IS_NULL(0 * sizeof(i)), "");
  _Static_assert(!IS_NULL(0 && i) && !IS_NULL(0 && generic(i)) && !IS_NULL(1 ? 0 : i) && !IS_NULL(0 ? i : 0), "");
  _Static_assert(!IS_NULL(!(1 || i)) && !IS_NULL(0 && 1.5) && !IS_NULL(!1.5) && !IS_NULL((long)(0 && i) * 3), "");
  _Static_assert(__builtin_constant_p(0 && i) && (1 || i), "");
  return sizeof(int[1 || i]);
}

int ellipsis(void, ...); // expected-error {{'void' must be the first and only parameter if specified}}
void casts(int i) { (enum Later)i; } // expected-error {{cast to incomplete type 'enum Later'}}
enum Later { later };

int classify(int i, float f) {
  __builtin_isnan(i); // expected-error {{floating point classification requires}}
  __builtin_signbit(i); // expected-error {{floating point classification requires}}
  return __builtin_isnan(f) + __builtin_signbitf(i);
}

void alignments(int i) {
  __builtin_alloca_with_align(i, 64), __builtin_alloca_with_align(i, 8 * sizeof(i));
  __builtin_alloca_with_align(i, i); // expected-error {{argument to '__builtin_alloca_with_align' must be a constant integer}}
  __builtin_alloca_with_align(i, 48); // expected-error {{requested alignment}}
  __builtin_alloca_with_align(i, 4); // expected-error {{requested alignment}}
}

// Another definition can replace it.
const int weak __attribute__((weak)) = 1;
int of_weak = weak; // expected-error {{initializer element is not a compile-time constant}}

_Thread_local int thread_once;
_Thread_local int thread_once;

// A function without a prototype gets promoted arguments.
int promoted();
int promoted(int, double, char *, unsigned);
int not_promoted();
int not_promoted(char); // expected-error {{conflicting types for 'not_promoted'}}
int old_style(float, short);
int old_style(a, b) float a; short b; { return a + b; }
int old_style_first(a) _Bool a; { return a; }
int old_style_first(_Bool); // expected-error {{conflicting types for 'old_style_first'}}
// A builtin function has its own parameters: this passes a float.
double floor(); float sqrtf(); int toupper();
_Static_assert(__builtin_types_compatible_p(int(int), int()) && !__builtin_types_compatible_p(int(char), int()), "");

struct ConstArray { const int a[2]; int b; };
struct DeepConst { struct { union { const int i; } u; } s; };
void assign(struct ConstArray *p, struct DeepConst *q) {
  struct ConstArray copied = *p;
  p->b = copied.b;
  *p = copied; // expected-error {{cannot assign to lvalue with const-qualified data member 'a'}}
  *q = *q; // expected-error {{cannot assign to lvalue with nested const-qualified data member 'i'}}
}

struct Incomplete;
void discard(struct Incomplete *p, void *q) {
  &*p, (void)p, (void)*q;
  *p; // expected-error {{incomplete type 'struct Incomplete'}}
  (void)*p; // expected-error {{incomplete type 'struct Incomplete'}}
}

// The conditional operator has the composite type of two pointers.
void composite(int n, int (*unknown)[], int (*known)[3], int (*variable)[n], int (*unproto)(), int (*proto)(int *)) {
  _Static_assert(sizeof *(n ? unknown : known) == 12 && sizeof *(0 ? known : unknown) == 12, "");
  _Static_assert(_Generic(n ? variable : known, int (*)[3]: 1) && _Generic(n ? unproto : proto, int (*)(int *): 1), "");
  (void)sizeof *(n ? unknown : variable);
  (void)sizeof *unknown; // expected-error {{incomplete type 'int[]'}}
}

// Qualifiers of an array are those of its elements. Types that do not agree give void *.
void qualifiers(int n, const int (*constant)[3], const int (*unknown)[], void *v, const int *c, long *l) {
  _Static_assert(_Generic(n ? constant : constant, const int (*)[3]: 1) && _Generic(n ? unknown : constant, const int (*)[3]: 1), "");
  _Static_assert(_Generic(n ? c : l, void *: 1), "");
  // A cast of a pointer is no null pointer constant.
  _Static_assert(_Generic(n ? c : (void *)(void *)0, const void *: 1) && _Generic(n ? c : (void *)0, const int *: 1), "");
}

// The value of a bit-field is promoted by its width, and is no bit-field behind an operator.
struct Bits { unsigned u3 : 3, u32 : 32; unsigned long u40 : 40; } bits;
_Static_assert(_Generic(bits.u3 ?: 1, int: 1) && _Generic(bits.u32 ?: 1, unsigned: 1), "");
__typeof__(+bits.u32) plus;
__typeof__(1 ? bits.u40 : 0ul) chosen;
__typeof__(bits.u40) bit_field; // expected-error {{'typeof' to bit-field}}

// A cast can name an atomic type.
_Static_assert(sizeof((_Atomic int)1) == 4, "");

// Both operands are checked.
int neither = __builtin_choose_expr(1, 2, &3); // expected-error {{cannot take the address}}
int subscripted(int f(void)) { return f[0]; } // expected-error {{subscript of pointer to function type 'int (void)'}}

// Elements of a flexible array have a place only behind the whole object.
struct Flexible { int n; int d[]; } flexible = {1, {2, 3}}, *literal;
struct Flexible flexible_elements[2] = {{1, {}}, {2}};
struct Flexible overlapping[2] = {{1, {2}}, {3}}; // expected-error {{initialization of flexible array member is not allowed}}
struct Flexible designated[2] = {[0].d = {1}}; // expected-error {{initialization of flexible array member is not allowed}}
struct { int i; struct Flexible f; } holds_flexible = {1, {2}}, overruns = {1, .f.d = {2}}; // expected-error {{initialization of flexible array member is not allowed}}

void labels(int i) {
  if (i) in_if: int j; // expected-error {{expected expression}}
  switch (i) case 1: default: int j; // expected-error {{expected expression}}
  while (i) { in_block: int j; }
  do in_loop: i--; while (i);
}

int cpu_name(void) { return __builtin_cpu_is("cyrix"); } // expected-error {{invalid cpu name for builtin}}
int cpu_variable(const char *p) { return __builtin_cpu_supports(p); } // expected-error {{expression is not a string literal}}

// The old value of a bit-field is not known when its type is compared with that of the elements.
typedef int V __attribute__((vector_size(16)));
void add_vector(V v) {
  bits.u40 += v; // expected-error {{type}}
}
