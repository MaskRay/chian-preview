// The arguments of __builtin_verbose_trap are constant strings; the call is a trap.
// RUN: %S/Inputs/verify.py %s -std=c++11
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: lamvil++ -std=c++20 -fno-clang -DRUN -O2 %s -o %t
// RUN: sh -c '%t; test $? -gt 128' 2> /dev/null
static_assert(__has_builtin(__builtin_verbose_trap), "");
char const array[] = "array";
char const *const pointer = "pointer";
char const unterminated[] = {'a', 'b'};
template <const char *category> [[noreturn]] void fail() { __builtin_verbose_trap(category, pointer); }
#ifdef RUN
int main() { fail<array>(); }
#else
int valid(int n) {
  if (n)
    return n;
  __builtin_verbose_trap("" "a", array + 1);
}
void invalid(const char *p) {
  fail<array>();
  __builtin_verbose_trap(""); // expected-error {{arguments}}
  __builtin_verbose_trap("", 0); // expected-error {{must be a pointer to a constant string}}
  __builtin_verbose_trap(p, ""); // expected-error {{must be a pointer to a constant string}}
  __builtin_verbose_trap("", unterminated); // expected-error {{must be a pointer to a constant string}}
  __builtin_verbose_trap("a$", ""); // expected-error {{must not contain $}}
}
#endif
