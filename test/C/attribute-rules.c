// Where attributes can stand in C, with how many arguments, and with which others.
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=gnu17
__attribute__((noreturn)) int a;
__attribute__((noreturn)) void f(void);
_Noreturn void g(void);
[[noreturn]] void h(void);
[[nodiscard("a", "b")]] int nd(void); // expected-error {{'nodiscard' attribute takes no more than 1 argument}}
typedef void F(void);
__attribute__((noreturn)) F ff;
F *fp __attribute__((noreturn));
struct __attribute__((noreturn)) S { int x __attribute__((flatten)); }; // expected-error {{'flatten' attribute only applies to functions}}
enum __attribute__((flatten)) E { e __attribute__((flatten)) }; // expected-error 2 {{'flatten' attribute only applies to functions}}
static int si __attribute__((weak)); // expected-error {{weak declaration cannot have internal linkage}}
static void sf(void) __attribute__((weak)); // expected-error {{weak declaration cannot have internal linkage}}
__attribute__((hot)) void f1(void);
__attribute__((cold)) void f1(void); // expected-error {{'cold' and 'hot' attributes are not compatible}}
__attribute__((visibility("hidden"))) void v(void);
__attribute__((visibility("default"))) void v(void); // expected-error {{visibility does not match previous declaration}}
void p(int x __attribute__((noreturn)), void (*q)(void) __attribute__((noreturn)));
int old(x) int x __attribute__((noreturn)); { return x; }
void st(void) {
  __attribute__((noreturn)) int l;
  __attribute__((noreturn)); // expected-error {{'noreturn' attribute cannot be applied to a statement}}
lab: __attribute__((noreturn));
  goto lab;
  { __attribute__((unused)) lab2: __attribute__((unused)) int k; goto lab2; }
  int *[[noreturn]] z; // expected-error {{'noreturn' attribute cannot be applied to types}}
  int [[noreturn]] y; // expected-error {{'noreturn' attribute cannot be applied to types}}
}
__attribute__((cold("x"))) void co(void); // expected-error {{'cold' attribute takes no arguments}}
__attribute__((alias)) void al(void); // expected-error {{'alias' attribute takes one argument}}
__attribute__((section("a", "b"))) int se; // expected-error {{'section' attribute takes one argument}}
// unavailable
#define NO __attribute__((unavailable))
struct NO Old {
  int i;
};
struct Members {
  int a NO, b;
  union {
    int c NO;
  };
};
enum { X1 NO, X2 };
enum NO Numbers { N1 };
int old_function() NO, old_variable NO;
int uses(struct Old *o, struct Members *m) { // expected-error {{'Old' is unavailable}}
  struct {
    struct Members m;
  } nested = {.m.a = 1}; // expected-error {{'a' is unavailable}}
  struct Members made = {.b = 1, .a = 2}; // expected-error {{'a' is unavailable}}
  struct Members list = {1}; // expected-error {{'a' is unavailable}}
  m->b = m->a; // expected-error {{'a' is unavailable}}
  m->c = X2 + N1; // expected-error {{'c' is unavailable}} expected-error {{'N1' is unavailable}}
  enum Numbers n = X1; // expected-error {{'Numbers' is unavailable}} expected-error {{'X1' is unavailable}}
  old_variable = 1; // expected-error {{'old_variable' is unavailable}}
  return old_function(); // expected-error {{'old_function' is unavailable}}
}
NO int may_use(struct Old *o) { return o->i + old_function(); }

// musttail
int no_prototype(), one(int), of_pointer(const int *);
int tail(int x) {
  if (x == 1)
    __attribute__((musttail)) return one(x);
  __attribute__((musttail)) return no_prototype(); // expected-error {{requires that both caller and callee functions have a prototype}}
}
int label(int x) {
begin:
  __attribute__((musttail)) return one(x); // expected-error {{attribute cannot be applied to a declaration}}
}
int old_tail() {
  __attribute__((musttail)) return one(1); // expected-error {{requires that both caller and callee functions have a prototype}}
}
int similar(int p[]) { [[clang::musttail]] return of_pointer(p); }
int size(int n) {
  int a[n];
  __attribute__((musttail)) return one(n);
}
void clean(int *);
int with_cleanup(int x) {
  goto end; // expected-error {{cannot jump from this goto statement to its label}}
  __attribute__((cleanup(clean))) int v;
end:
  [[clang::musttail]] return one(x); // expected-error {{cannot perform a tail call from this return statement}}
}
void clean_any(void *), clean_unsigned(unsigned *), clean_two(int *, int), clean_value(int), clean_array(int (*)[]);
int clean_const(const int *, ...);
void cleanups(int n) {
#define CLEANUP(f) __attribute__((cleanup(f)))
  int a CLEANUP(clean), b CLEANUP(clean_any), c[2] CLEANUP(clean_array), d[n] CLEANUP(clean_array);
  const int e CLEANUP(clean) = 1;
  int f CLEANUP(clean_const), g CLEANUP(clean_unsigned), h CLEANUP(clean); // expected-error {{'cleanup' function 'clean_unsigned' parameter has type 'unsigned int *' which is incompatible with type 'int *'}}
  int i CLEANUP(clean_two); // expected-error {{'cleanup' function 'clean_two' must take 1 parameter}}
  int j CLEANUP(clean_value); // expected-error {{'cleanup' function 'clean_value' parameter has type 'int' which is incompatible with type 'int *'}}
  int k CLEANUP(n); // expected-error {{'cleanup' argument 'n' is not a function}}
}
[[_Noreturn]] int r1; // expected-error {{'_Noreturn' attribute only applies to functions}}
[[clang::likely]] int r2; // expected-error {{'clang::likely' attribute cannot be applied to a declaration}}
// Only C++ has these.
[[likely]] int r3;
struct R { [[no_unique_address]] int bits : 3; };
