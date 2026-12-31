// RUN: %S/Inputs/verify.py %s -std=c++26
// RUN: not lamvil -std=c++23 -fno-clang -fsyntax-only -DOLD %s 2>&1 | grep 'expansion statements are only supported in C++2c'
#ifdef OLD
void old() { template for (int i : {1}) {} }
#else
void g(int);
void syntax(int n) {
  template for (extern int x : {1}) {} // expected-error {{expansion variable 'x' may not be declared 'extern'}}
  template for (static int x : {1}) {} // expected-error {{expansion variable 'x' may not be declared 'static'}}
  template for (auto x : {undeclared}) {} // expected-error {{use of undeclared identifier 'undeclared'}}
}
void loop() {
  template for (int i = 0; i < 3; ++i) {} // expected-error {{expansion statement must use the syntax of a range-based for loop}}
}
template <class... Ts> void packs(Ts... ts) {
  template for (auto x : {ts}) {} // expected-error {{contains unexpanded parameter pack}}
}

// Each element has errors of its own.
void elements() {
  template for (int x : {1, "a", 2}) {} // expected-error {{cannot initialize a variable of type 'int' with an lvalue of type 'const char[2]'}}
  template for (constexpr int x : {1, 2})
    static_assert(x == 1); // expected-error {{static assertion failed}}
  template for (auto x : {1}) {
    int x; // expected-error {{redefinition of 'x'}}
  }
}
void empty() {
  template for (auto x : {}) static_assert(false);
  template for (auto x : {}) undeclared; // expected-error {{use of undeclared identifier 'undeclared'}}
  template for (auto x : {}) g("a"); // expected-error {{no matching function for call to 'g'}}
}

// Labels and cases belong to one copy.
void labels(int n) {
  template for (auto x : {1, 2}) {
    a:; // expected-error {{labels are not allowed in expansion statements}}
  }
  template for (auto x : {1, 2}) {
    __label__ a;
    goto a;
    a:;
    [] { b:; }();
  }
  switch (n) {
    template for (auto x : {1, 2}) {
      case 1:; // expected-error {{'case' belongs to 'switch' outside enclosing expansion statement}}
    }
  }
  switch (n) {
    template for (auto x : {}) {
      default:; // expected-error {{'default' belongs to 'switch' outside enclosing expansion statement}}
    }
  }
  switch (n) {
  case 1:
    template for (constexpr int x : {1, 2})
      switch (n) {
      case x:
      case 2:; // expected-error {{duplicate case value}}
      }
  }
}

// What has no elements.
struct Bases { int a; };
struct Both : Bases { int b; };
struct Begin { int *begin(); };
void ranges(int *p) {
  template for (auto x : 1) {} // expected-error {{type 'int'}}
  template for (auto x : p) {} // expected-error {{type 'int *'}}
  template for (auto x : [] {}) {} // expected-error {{cannot expand lambda closure type}}
  template for (auto x : Both()) {} // expected-error 1+ {{'Both'}}
  template for (auto x : Begin()) g(x);
  template for (constexpr auto x : Bases()) {} // expected-error 1+ {{must be initialized by a constant expression}}
}
#endif
