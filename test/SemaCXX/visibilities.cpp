// RUN: %S/Inputs/verify.py %s -std=c++17
// Attributes for the visibility that differ
#define V(x) __attribute__((visibility(#x)))
template <class T> struct V(hidden) A { T f(); };
extern template struct V(default) A<int>;
template struct A<int>;
template <class T> struct V(default) B { T f(); };
extern template struct B<int>;
template struct V(hidden) B<int>;
template <class T> struct C { T f(); };
extern template struct V(default) C<int>;
extern template struct V(hidden) C<int>;
template struct V(protected) C<int>;
template <> struct V(hidden) B<char>;
template <> struct V(default) B<char>;
template <class T> struct V(hidden) B; // expected-error {{visibility does not match previous declaration}}
template <> struct C<char> { V(default) static const char value[]; };
const char C<char>::value[] = "x";
V(default) extern const char C<char>::*unused;
#pragma GCC visibility push(hidden)
void V(default) f1();
void f2();
#pragma GCC visibility pop
void f1();
void V(hidden) f1(); // expected-error {{visibility does not match previous declaration}}
void V(hidden) V(default) twice(); // expected-error {{visibility does not match previous declaration}}
template <class T> void V(hidden) f3();
template <> void V(default) f3<int>();
template <> void V(hidden) f3<int>() {} // expected-error {{visibility does not match previous declaration}}
// The pragmas in a namespace with the attribute are pairs.
#pragma GCC visibility pop // expected-error {{#pragma visibility pop with no matching #pragma visibility push}}
#pragma GCC visibility push(protected)
namespace N1 V(hidden) {
#pragma GCC visibility pop // expected-error {{#pragma visibility pop with no matching #pragma visibility push}}
#pragma GCC visibility push(default)
#pragma GCC visibility pop
} // namespace N1 V(hidden)
#pragma GCC visibility pop
namespace N2 V(hidden) {
#pragma GCC visibility push(protected) // expected-error {{#pragma visibility push with no matching #pragma visibility pop}}
} // namespace N2 V(hidden)
namespace N3 {
#pragma GCC visibility push(protected)
}
#pragma GCC visibility pop
int in_trial = [] {
#pragma GCC visibility push(hidden)
  return 1;
#pragma GCC visibility pop
}() < 2;
// type_visibility is checked by itself, and an unknown one does nothing.
#define TV(x) __attribute__((type_visibility(#x)))
struct TV(hidden) D;
struct V(default) D;
struct TV(default) D {}; // expected-error {{visibility does not match previous declaration}}
struct V(hidden) V(unknown) TV(unknown) E;
struct V(hidden) TV(hidden) E {};
enum TV(hidden) F {};
typedef int G TV(hidden);
TV(hidden) void f4(); // expected-error {{'type_visibility' attribute only applies to types and namespaces}}
