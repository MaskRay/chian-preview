// Bodies, default arguments and initializers that nothing uses, and the instances that only they use.
// RUN: %S/Inputs/verify.py %s
// RUN: %S/Inputs/verify.py %s -fnew-frontend
inline int inlined() { return undeclared; } // expected-error {{use of undeclared identifier 'undeclared'}}
static int internal() { return undeclared; } // expected-error {{use of undeclared identifier 'undeclared'}}
constexpr int constant() { undeclared; return 1; } // expected-error {{use of undeclared identifier 'undeclared'}}

struct Members {
  Members() : y(1) {} // expected-error {{member initializer 'y' does not name a non-static data member or base class}}
  int body() { return undeclared; } // expected-error {{use of undeclared identifier 'undeclared'}}
  void default_argument(int x = undeclared); // expected-error {{use of undeclared identifier 'undeclared'}}
  int initializer = undeclared; // expected-error {{use of undeclared identifier 'undeclared'}}
};

struct Incomplete;
struct Holder {
  Incomplete *a;
  int f() { return a->x; } // expected-error {{incomplete type 'Incomplete'}}
};

inline int in_lambda(Members a) {
  auto l = [=] { return a.x; }; // expected-error {{no member named 'x' in}}
  return 0;
}

void local() {
  struct A {
    int x = undeclared; // expected-error {{use of undeclared identifier 'undeclared'}}
    void g(int x = undeclared) {} // expected-error {{use of undeclared identifier 'undeclared'}}
  };
}

// Several errors in one function.
inline int several(int x) {
  x = one; // expected-error {{use of undeclared identifier 'one'}}
  if (x) {
    two(x); // expected-error {{use of undeclared identifier 'two'}}
    return x;
  }
  return three; // expected-error {{use of undeclared identifier 'three'}}
}

template <class T> int function() { return T::nothing; } // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
inline int uses_function() { return function<int>(); }
template <class T> int from_static() { return T::nothing; } // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
static int uses_from_static() { return from_static<int>(); }
template <class T> struct Class {
  int g() { return T::nothing; } // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
inline int uses_member(Class<int> &b) { return b.g(); }
template <class T> struct Destructor {
  ~Destructor() { T::nothing(); } // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
inline void uses_destructor() { Destructor<int> b; }
template <class T> struct Virtual {
  Virtual() {}
  virtual void v() { T::nothing(); } // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
inline void uses_virtual() { Virtual<int> b; }
template <class T> struct Static { static int v; };
template <class T> int Static<T>::v = T::nothing; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
inline int uses_static() { return Static<int>::v; }
