// Strings that only the compiler reads.
// RUN: %S/Inputs/verify.py %s -std=c++26 -fnew-frontend
extern R"(C)" int f();
extern L"C" int g(); // expected-error {{an unevaluated string literal cannot have an encoding prefix}}
void h() = delete("h");
void i() = delete(u8"i"); // expected-error {{an unevaluated string literal cannot have an encoding prefix}}
