// Where a declaration in a template takes the name of a parameter of it, and where it does not.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <class T> void statements(int (&r)[1]) {
  for (int T : r) // expected-error {{declaration of 'T' shadows template parameter}}
    ;
  for (int T = 0;;) // expected-error {{declaration of 'T' shadows template parameter}}
    if (int T = 1)
      break;
  try {
  } catch (int T) { // expected-error {{declaration of 'T' shadows template parameter}}
  }
  auto param = [](int T) {}; // expected-error {{declaration of 'T' shadows template parameter}}
  auto own = []<class T>(T) {}; // expected-error {{declaration of 'T' shadows template parameter}}
  extern int T; // expected-error {{declaration of 'T' shadows template parameter}}
}
template <class T> void local_class() {
  struct T; // expected-error {{declaration of 'T' shadows template parameter}}
}
template <class T> void local_function() {
  void T(); // expected-error {{declaration of 'T' shadows template parameter}}
}
template <class T> void inner() {
  // Only the first one shadows the parameter.
  int T; // expected-error {{declaration of 'T' shadows template parameter}}
  {
    int T;
  }
}
template <class T> struct A {
  enum class E { T }; // expected-error {{declaration of 'T' shadows template parameter}}
  int (*pointer)(int T); // expected-error {{declaration of 'T' shadows template parameter}}
  template <class U> void U(); // expected-error {{declaration of 'U' shadows template parameter}}
  struct B {
    void f(int T); // expected-error {{declaration of 'T' shadows template parameter}}
  };
  union {
    int member;
    T typed;
  };
  struct Outside;
};
template <template <class T> class T> struct OnlyInItsList;
template <class T, template <class T> class U> struct InAnotherList; // expected-error {{declaration of 'T' shadows template parameter}}

// The names of the parameters are those of the definition.
template <class V> struct A<V>::Outside {
  int V; // expected-error {{declaration of 'V' shadows template parameter}}
};
// A name that is not declared is no parameter.
template <class T> void broken(const Unknown<T> &); // expected-error {{'Unknown'}}
template <class T> void broken(const A<T> &);
// What is no parameter of a template around.
struct Plain {
  int T;
  template <class T> void f() { this->T = 1; }
  void g(int T);
};
void abbreviated(auto x) {
  goto T;
T:;
}
