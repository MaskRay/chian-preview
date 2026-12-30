// Where attributes can stand in C, with how many arguments, and with which others.
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=gnu17 -fnew-frontend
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
