// Strings that only the compiler reads.
// RUN: %S/Inputs/verify.py %s -std=c++26
extern R"(C)" int f();
extern L"C" int g(); // expected-error {{an unevaluated string literal cannot have an encoding prefix}}
void h() = delete("h");
void i() = delete(u8"i"); // expected-error {{an unevaluated string literal cannot have an encoding prefix}}
extern "C"_s int ext_udl(); // expected-error {{string literal with user-defined suffix cannot be used here}}
void del_udl() = delete("x"_s); // expected-error {{string literal with user-defined suffix cannot be used here}}
int asm_ok asm("ok");
int asm_wide asm(L"w"); // expected-error {{cannot use wide string literal in 'asm'}}
int asm_u8 asm(u8"u"); // expected-error {{cannot use unicode string literal in 'asm'}}
int asm_u16 asm(u"u"); // expected-error {{cannot use unicode string literal in 'asm'}}
int asm_u32 asm(U"u"); // expected-error {{cannot use unicode string literal in 'asm'}}
int asm_concat asm("" L"w"); // expected-error {{cannot use wide string literal in 'asm'}}
int asm_udl asm("x"_s); // expected-error {{string literal with user-defined suffix cannot be used here}}
asm(L""); // expected-error {{cannot use wide string literal in 'asm'}}
void asm_stmt() {
  asm(u8""); // expected-error {{cannot use unicode string literal in 'asm'}}
}
[[deprecated("x"_s)]] void dep_udl(); // expected-error {{string literal with user-defined suffix cannot be used here}}
[[nodiscard("x"_s)]] int nodiscard_udl(); // expected-error {{string literal with user-defined suffix cannot be used here}}
__attribute__((section("x"_s))) int sec_udl; // expected-error {{string literal with user-defined suffix cannot be used here}}
[[gnu::section("x"_s)]] int gnu_sec_udl; // expected-error {{string literal with user-defined suffix cannot be used here}}
__attribute__((visibility("x"_s))) void vis_udl(); // expected-error {{string literal with user-defined suffix cannot be used here}}
__attribute__((deprecated("a", "x"_s))) void dep2_udl(); // expected-error {{string literal with user-defined suffix cannot be used here}}
__attribute__((annotate("x"_s))) int ann_udl; // expected-error {{string literal with user-defined suffix cannot be used here}}
static_assert(true, "x"_s); // expected-error {{no matching literal operator}}
static_assert(true, "" "x"_s); // expected-error {{no matching literal operator}}
struct StaticMsg {
  constexpr const char *data() const { return "ok"; }
  constexpr decltype(sizeof(0)) size() const { return 2; }
};
constexpr StaticMsg operator""_msg(const char *, decltype(sizeof(0))) { return {}; }
constexpr const char *operator""_cstr(const char *s, decltype(sizeof(0))) { return s; }
constexpr int operator""_align(const char *, decltype(sizeof(0))) { return 16; }
__attribute__((aligned("x"_align))) int aligned_ok;
__attribute__((annotate("a", "x"_cstr))) int annotate_ok;
[[unknown_attr("x"_s)]] void unknown_attr_ok();
[[deprecated("x"_cstr)]] void dep_declared_udl(); // expected-error {{string literal with user-defined suffix cannot be used here}}
__attribute__((section("x"_cstr))) int sec_declared_udl; // expected-error {{string literal with user-defined suffix cannot be used here}}
static_assert(true, "x"_msg);
static_assert(true, "x"_cstr); // expected-error {{the message in a static assertion must be a string literal or an object with 'data()' and 'size()' member functions}}
