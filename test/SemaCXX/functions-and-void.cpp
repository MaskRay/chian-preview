// Pointers to functions and void * are only compared as an extension, which does not count for a constraint.
// RUN: %S/Inputs/verify.py %s -std=c++20
void *v;
void (*f)();
template <class T, class U> concept Comparable = requires(T t, U u) { t == u; };
static_assert(!Comparable<void *, void (*)()>);
bool a = v == f, b = f != v;
bool c = v < f;        // expected-error {{comparison of distinct pointer types ('void *' and 'void (*)()')}}
auto d = true ? v : f; // expected-error {{incompatible operand types ('void *' and 'void (*)()')}}
