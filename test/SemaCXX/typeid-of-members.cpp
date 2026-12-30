// RUN: %S/Inputs/verify.py %s -std=c++20
// Members in the operand of typeid
namespace std { class type_info; }
class Poly { virtual ~Poly(); };
struct S { int m; };
const std::type_info& k = typeid(S::m);
const std::type_info& n = typeid(*(Poly*)(0*sizeof S::m));
// expected-no-diagnostics
