// RUN: %S/Inputs/verify.py %s -std=c++20
// Members in the operand of typeid
namespace std { class type_info; }
class Poly { virtual ~Poly(); };
struct S { int m; };
const std::type_info& k = typeid(S::m);
const std::type_info& n = typeid(*(Poly*)(0*sizeof S::m));
typedef void Const() const;
void ofTypes(int n) {
  typeid(Const); // expected-error {{of 'typeid' cannot have}}
  typeid(Const S::*);
  typeid(char[n]); // expected-error {{'typeid' of variably modified type}}
}
