// Only the analysis knows what a base of a local class has whose arguments name that class.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class D> struct Base {
  using Self = Base;
  int member;
  static int variable;
  struct Nested {
    static constexpr int value = 3;
  };
  template <class T> void function();
  Base(int = 0);
};
void valid() {
  struct Local : Base<Local> {
    using Self::Self;
    using Self::member;
    int initialized = member;
    int f() { return member + variable; }
    int g() { return [this] { return member; }(); }
    void h() { function<int>(), member++, Self::member = Nested::value; }
    struct Inner {
      int f() { return variable; }
    };
  };
  Local x(1);
  struct Derived : Local {
    int f() { return member; }
  };
}
void invalid() {
  struct Local : Base<Local> {
    int f() { return missing; } // expected-error {{use of undeclared identifier 'missing'}}
    int g() { return missing_scope::x; } // expected-error {{use of undeclared identifier 'missing_scope'}}
    int h() { return missing_function(1); } // expected-error {{use of undeclared identifier 'missing_function'}}
  };
}
