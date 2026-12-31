// The members of a local class are instantiated with the function, also if nothing uses them.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T> void function() {
  struct A {
    void member(T t) { *t; } // expected-error {{indirection requires pointer operand ('int' invalid)}}
    A(T t) : x(*t) {}        // expected-error {{indirection requires pointer operand ('int' invalid)}}
    ~A() { T(); }
    int x;
    int y = *T(); // expected-error {{indirection requires pointer operand ('int' invalid)}}
    void constrained(T t) requires(sizeof(T) == 1) { *t; }
    void none(T);
    struct B {
      void nested(T t) { *t; } // expected-error {{indirection requires pointer operand ('int' invalid)}}
    };
  };
  if constexpr (sizeof(T) == 1) {
    struct C {
      void discarded(T t) { *t; }
    };
  }
  [] {
    struct D {
      void in_lambda(T t) { *t; } // expected-error {{indirection requires pointer operand ('int' invalid)}}
    };
  };
}
template <class T> struct Base {
  void unused(T t) { *t; }
};
template <class T> struct S : Base<T> {
  struct Member {
    void unused(T t) { *t; }
  };
  void f() {
    Member m;
    struct Local : Base<T> {
      void g(T t) { *t; } // expected-error {{indirection requires pointer operand ('int' invalid)}}
    } l;
  }
};
void use() {
  function<int>();
  function<int *>();
  S<int>().f();
}
