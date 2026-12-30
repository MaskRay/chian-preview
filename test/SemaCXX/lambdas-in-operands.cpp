// RUN: %S/Inputs/verify.py %s -std=c++17
// Lambdas in template arguments and unevaluated operands
template <auto> struct V {};
template <class T> struct U {};
typedef int I;
int s1 = sizeof([] { return 0; }()); // expected-error {{lambda expression in an unevaluated operand}}
bool n1 = noexcept([] { return 0; }()); // expected-error {{lambda expression in an unevaluated operand}}
V<[] { return 0; }()> v1; // expected-error {{a lambda expression cannot appear in this context}}
int ok = [] { return sizeof(int); }();
int inner = [] { V<3> v; return sizeof(v); }();
typedef int A2[([] { return 2; })()];
