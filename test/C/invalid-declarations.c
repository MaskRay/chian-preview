// Declarations that are wrong only in C, or that nothing uses. K&R definitions against prototypes.
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=gnu17
int g(void);

// The last declaration counts, also one in a block.
extern int a[];
void block(void) { extern int a[10]; }
extern int a[5]; // expected-error {{redeclaration of 'a' with a different type: 'int[5]' vs 'int[10]'}}

// alignas is a specifier.
_Alignas(8) char first; char _Alignas(8) second;
char behind _Alignas(8); // expected-error {{expected ';'}}
struct BitField { _Alignas(8) int i : 3; }; // expected-error {{attribute cannot be applied to a bit-field}}

// [*] has a meaning only in a prototype.
void star(int x[*], int (*p)(int y[*][*]));
int star_of_file[*]; // expected-error {{star modifier used outside of function prototype}}
void star_in_body(void) { (void)sizeof(int[*]); } // expected-error {{star modifier used outside of function prototype}}
void star_in_definition(int x[*]) {} // expected-error {{variable length array must be bound in function definition}}

// Structures that only a parameter or a cast has.
void parameter(struct A { int a[-1]; } *); // expected-error {{declared as an array with a negative size}}
void cast(void *p) { (void)(struct { int a[-1]; } *)p; } // expected-error {{declared as an array with a negative size}}
void variable(int n) { typedef int T[n]; struct S { T *p; } s; } // expected-error {{fields must have a constant size}}

enum Plain { P };
typedef enum Plain Alias;
enum Fixed : Alias { F }; // expected-error {{is an invalid underlying type}}

// The arguments are promoted.
int promoted(int, double, const char *);
int promoted(a, b, c) char a; float b; char *c; { return a; }
int written(char, float);
int written(a, b) char a; float b; { return a; }
int wider(long);
int wider(a) int a; { return a; } // expected-error {{conflicting types for 'wider'}}
int fewer(a) int a; { return a; }
int fewer(int, int); // expected-error {{conflicting types for 'fewer'}}

// The compiler knows the parameters of these.
double ceil(), floor();
double without(void) { return ceil(); } // expected-error {{expected 1, have 0}}
double sin();
double sin(x) int x; { return x; } // expected-error {{conflicting types for 'sin'}}
float rintf();
float rintf() { return 1; }
float own(void) { return rintf(); }
_Static_assert(_Generic(&floor, double (*)(int *): 0, default: 1), "");

// Only = starts an initializer, and a member has none.
int braces {0}; // expected-error {{expected ';'}}
struct Members {
  int *p {0}; // expected-error {{expected ';'}}
  int equal = 1; // expected-error {{expected ';'}}
  int bits : 3 = 1; // expected-error {{expected ';'}}
};
void local_braces(void) { static int s {0}; } // expected-error {{expected ';'}}

// No implicit int, and no linkage of C++.
int undeclared(a, b) int b; { return a + b; } // expected-error {{parameter 'a' was not declared, defaults to 'int'}}
int undeclared_only(a) { return a; } // expected-error {{parameter 'a' was not declared, defaults to 'int'}}
extern "C" int linkage; // expected-error {{expected }}
struct Flexible { int n; char a[]; };
struct Around { struct Flexible f; int i; };
void clear(struct Around *p) { __builtin_clear_padding(p); } // expected-error {{'struct Around' has flexible array member}}
int names(a, b); // expected-error {{a parameter list without types is only allowed in a function definition}}
int (*pointer_of_names)(a); // expected-error {{a parameter list without types is only allowed in a function definition}}
int inner_names(int g(a)) { return 0; } // expected-error {{a parameter list without types is only allowed in a function definition}}
int (*names_of_definition(a))(void) int a; { return 0; }

// The sizes can differ.
void repeated(int n) {
  typedef int V[n], W;
  typedef int W;
  typedef int V[n]; // expected-error {{redefinition of typedef for variably-modified type}}
  { typedef int V[n], W[n]; }
}

// Only a "gnu_inline" definition can be replaced.
inline int twice(void) { return 1; }
int twice(void) { return 2; } // expected-error {{redefinition of 'twice'}}

void weak_in_block(void) {
  extern __attribute__((weak)) int global;
  __attribute__((weak)) int local; // expected-error {{weak declaration cannot have internal linkage}}
}
