// RUN: %S/Inputs/verify.py %s -std=c++17
// Statements that are discarded
struct M {
  M(int);
  M(const M &);
};
void f1() {
  if constexpr (false) {
    undeclared; // expected-error {{use of undeclared identifier 'undeclared}}
  }
}
void f2() {
  if constexpr (false) {
    M m(1);
    return m; // expected-error {{void function 'f2' should not return a value}}
  }
}
void f3() {
  if constexpr (true)
    ;
  else {
    return 1; // expected-error {{void function 'f3' should not return a value}}
  }
}
int f10() {
  if constexpr (sizeof(int) == 5)
    return "x"; // expected-error {{cannot initialize return object of type 'int' with an lvalue of type 'const char[2]}}
  return 0;
}
int calls();
template <class T> void instance(T) { static_assert(sizeof(T) == 1); }
int f11(int n) {
  auto l = [&] {
    if constexpr (false) {
      instance(1);
      return calls() + n;
    }
    return 1;
  };
  if constexpr (false) {
  again:
    switch (n) {
    case 1:
      goto again;
    }
    for (int i : {1, 2}) // expected-error {{cannot deduce type of initializer list because std::initializer_list was not found; include <initializer_list>}}
      continue;
  } else if constexpr (true) {
    return l();
  } else {
    return missing; // expected-error {{use of undeclared identifier 'missing}}
  }
}
