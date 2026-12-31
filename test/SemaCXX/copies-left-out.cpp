// Before C++17 a copy that is left out needs its constructor.
// RUN: %S/Inputs/verify.py %s -std=c++11
struct Deleted {
  Deleted(int);
  Deleted(const Deleted &) = delete;
};
class Private {
  Private(const Private &);

public:
  Private(int);
};
struct Lvalue {
  Lvalue(int);
  Lvalue(Lvalue &);
  struct Ref {};
  Lvalue(Ref);
  operator Ref();
};
void take(Deleted);
const Deleted &r = Deleted(1);
Deleted listed{2};
Deleted returned() { return {3}; }
Lvalue by_conversion() { return Lvalue(4); }
Deleted f() { return Deleted(1); } // expected-error {{call to deleted constructor of 'Deleted'}}
Deleted d = Deleted(1);            // expected-error {{call to deleted constructor of 'Deleted'}}
Deleted e = 1;                     // expected-error {{deleted constructor}}
Private p() { return Private(1); } // expected-error {{private constructor}}
void g() {
  take(Deleted(1)); // expected-error {{call to deleted constructor of 'Deleted'}}
  take(1);          // expected-error {{deleted constructor}}
}
auto deduced() { return 1; } // expected-error {{'auto' return without trailing return type; deduced return types are a C++14 extension}}
auto generic = [](int, auto x) { return x; }; // expected-error {{'auto' not allowed in lambda parameter before C++14}}
