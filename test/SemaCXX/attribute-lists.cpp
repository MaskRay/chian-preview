// RUN: %S/Inputs/verify.py %s -std=c++20
// Lists of attributes in odd places, and arguments that nothing else reads
[[deprecated]] struct Alone {}; // expected-error {{misplaced attributes; expected attributes here}}
alignas(8) struct Aligned {}; // expected-error {{misplaced attributes; expected attributes here}}
[[deprecated]] enum Enum { e0 }; // expected-error {{misplaced attributes; expected attributes here}}
[[deprecated]] struct Declared; // expected-error {{misplaced attributes; expected attributes here}}
[[deprecated]] struct Used {} used;
[[deprecated]];
[[deprecated]] int; // expected-error {{an attribute list cannot appear here}}
template <class T> [[deprecated]] struct Template {}; // expected-error {{an attribute list cannot appear here}}
template <> [[deprecated]] struct Template<int> {}; // expected-error {{an attribute list cannot appear here}}
struct Outer {
  [[deprecated]] struct Inner {};
  virtual [[deprecated]] void m(); // expected-error {{an attribute list cannot appear here}}
  [[deprecated]] friend struct Used; // expected-error {{an attribute list cannot appear here}}
};
void local() {
  [[deprecated]] struct Local {}; // expected-error {{an attribute list cannot appear here}}
}
inline [[deprecated]] void middle(); // expected-error {{an attribute list cannot appear here}}
int [[]] static also_middle; // expected-error {{an attribute list cannot appear here}}
void parameter(const [[]] int x); // expected-error {{an attribute list cannot appear here}}
struct Behind {} [[deprecated]] behind; // expected-error {{'deprecated' attribute cannot be applied to types}}
struct BehindGNU {} __attribute__((deprecated));
enum Fixed {} [[]] fixed;

// [[packed]] is unknown; the type has [[clang::lifetimebound]], not the function.
struct [[packed]] Unpacked { char c; int i; };
struct [[gnu::packed]] Packed { char c; int i; };
static_assert(sizeof(Unpacked) == 8 && sizeof(Packed) == 5);
struct Bound { int x; int &get() [[clang::lifetimebound]]; };
int &bound(int &x [[clang::lifetimebound]]);
void thread() { thread_local int x __attribute__((tls_model("initial-exec"))); static int y __attribute__((section("y"))); }
int not_thread() __attribute__((tls_model("initial-exec"))); // expected-error {{'tls_model' attribute only applies to thread-local variables}}

[[deprecated(0)]] int number; // expected-error {{expected string literal as argument of 'deprecated' attribute}}
struct [[nodiscard(0)]] Discarded {}; // expected-error {{expected string literal as argument of 'nodiscard' attribute}}
[[deprecated((("parentheses")))]] int in_parentheses;
template <int... N> [[noreturn...]] void pack(); // expected-error {{attribute 'noreturn' cannot be used as an attribute pack}}
enum alignas(8) AlignedEnum { e1 }; // expected-error {{'alignas' attribute cannot be applied to an enumeration}}
typedef int Aligned8 alignas(8); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
void aligned_parameter(alignas(8) int x); // expected-error {{'alignas' attribute cannot be applied to a function parameter}}
int statement(int n) {
  [[likely, unlikely]] n++; // expected-error {{'unlikely' and 'likely' attributes are not compatible}}
label:
  [[gnu::unused]] return n; // expected-error {{'gnu::unused' attribute cannot be applied to a statement}}
  try {
  } catch (alignas(8) int e) { // expected-error {{'alignas' attribute cannot be applied to a 'catch' variable}}
  }
}

// Groups of a pragma
#pragma clang attribute pop // expected-error {{no matching '#pragma clang attribute push'}}
#pragma clang attribute Name.push(__attribute__((weak)), apply_to = function) // expected-error {{unterminated '#pragma clang attribute push' at end of file}}
#pragma clang attribute push(__attribute__((weak))) // expected-error {{expected ','}}
