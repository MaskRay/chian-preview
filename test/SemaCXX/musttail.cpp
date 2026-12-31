// Attribute musttail: which calls can take the place of the function
// RUN: %S/Inputs/verify.py %s -std=c++20
#define TAIL [[clang::musttail]]

struct Destroyed {
  ~Destroyed();
  int get();
};
struct Plain {
  int a;
  Plain operator+(Plain);
  operator int();
};
void clean(int *);
void nothing();
int none(), one(int), variadic(int, ...), by_value(Destroyed), by_reference(const Destroyed &);
int *pointer(int);
int &reference(int);
Plain plain(int);
Destroyed destroyed(int);

int places(int x) {
  TAIL one(x); // expected-error {{attribute only applies to return statements}}
  TAIL { return 1; } // expected-error {{attribute only applies to return statements}}
  [[clang::musttail(1)]] return one(x); // expected-error {{attribute takes no arguments}}
}
void no_value() {
  TAIL return; // expected-error {{requires that the return value is the result of a function call}}
}
int is_call(int x) {
  if (x == 1)
    TAIL return x; // expected-error {{requires that the return value is the result of a function call}}
  if (x == 2)
    TAIL return int(one(x)); // expected-error {{requires that the return value is the result of a function call}}
  if (x == 3)
    TAIL return static_cast<int>(one(x)); // expected-error {{requires that the return value is the result of a function call}}
  if (x == 4)
    TAIL return x ? one(x) : 1; // expected-error {{requires that the return value is the result of a function call}}
  if (x == 5)
    TAIL return *pointer(x); // expected-error {{requires that the return value is the result of a function call}}
label:
  __attribute__((musttail)) return ((one(x)));
}
Plain copies(int x) {
  if (x)
    TAIL return plain(x);
  TAIL return Plain(plain(x)); // expected-error {{requires that the return value is the result of a function call}}
}
int converts(int x) {
  TAIL return plain(x); // expected-error {{cannot perform a tail call to function 'plain'}}
}
int result(int x) {
  TAIL return reference(x); // expected-error {{cannot perform a tail call to function 'reference'}}
}
const int *similar(int x) { TAIL return pointer(x); }
const int &other_reference(int x) {
  if (x)
    TAIL return reference(x); // expected-error {{cannot perform a tail call to function 'reference'}}
  return reference(x);
}
void *other_pointer(int x) {
  TAIL return pointer(x); // expected-error {{cannot perform a tail call to function 'pointer'}}
}
int behind_label(long x) {
label:
  __attribute__((musttail)) return one(x); // expected-error {{cannot perform a tail call to function 'one'}}
}
int parameters(long x) {
  if (x)
    TAIL return one(x); // expected-error {{cannot perform a tail call to function 'one'}}
  TAIL return none(); // expected-error {{cannot perform a tail call to function 'none'}}
}
int has_ellipsis(int x) {
  TAIL return variadic(x); // expected-error {{may not be used with variadic functions}}
}

// Nothing runs behind the call
int temporary(const Destroyed &x) {
  if (&x)
    TAIL return by_reference(x);
  TAIL return by_reference(Destroyed()); // expected-error {{trivially destructible}}
}
int argument(Destroyed x) {
  TAIL return by_value(x); // expected-error {{trivially destructible}}
}
Destroyed result_with_destructor(int x) {
  TAIL return destroyed(x); // expected-error {{trivially destructible}}
}
int variable(int x) {
  { Destroyed d; }
  static Destroyed s;
  int array[x];
  if (x)
    TAIL return one(x);
  Destroyed d;
  TAIL return one(x); // expected-error {{cannot perform a tail call from this return statement}}
}
int cleanup(int x) {
  __attribute__((cleanup(clean))) int v = 1;
  TAIL return one(x); // expected-error {{cannot perform a tail call from this return statement}}
}
void tries() {
  try {
    TAIL return nothing(); // expected-error {{cannot perform a tail call from this return statement}}
  } catch (...) {
  }
  try {
  } catch (...) {
    TAIL return nothing(); // expected-error {{cannot perform a tail call from this return statement}}
  }
  TAIL return nothing();
}
void whole() try {
  TAIL return nothing(); // expected-error {{cannot perform a tail call from this return statement}}
} catch (...) {
}

// The object is a parameter, too
struct Base {
  int in_base(int);
};
struct Members : Base {
  ~Members();
  void destroys() {
    TAIL return this->~Members(); // expected-error {{cannot perform a tail call to a destructor}}
  }
  int method(int) const;
  virtual int is_virtual(int);
  static int is_static(int);
  int calls(int x) {
    if (x == 1)
      TAIL return method(x);
    if (x == 2)
      TAIL return is_virtual(x);
    if (x == 3)
      TAIL return (this->*member)(x);
    if (x == 4)
      TAIL return in_base(x); // expected-error {{cannot perform a tail call to function 'in_base'}}
    TAIL return is_static(x); // expected-error {{cannot perform a tail call to}}
  }
  static int without_object(int x, Members *m) {
    TAIL return m->method(x); // expected-error {{cannot perform a tail call to non-static member function 'method'}}
  }
  int (Members::*member)(int);
};
int calls_static(int x) { TAIL return Members::is_static(x); }
Plain not_member(Plain a) {
  TAIL return a + a; // expected-error {{cannot perform a tail call to non-static member}}
}
auto lambda = [](int x) {
  TAIL return one(x); // expected-error {{cannot perform a tail call to}}
};

// Templates are checked when they are instantiated
template <class T> T instance(T x) {
  TAIL return one(x); // expected-error {{cannot perform a tail call to function 'one'}}
}
template <class T> int with_variable(int x) {
  T v;
  TAIL return one(x); // expected-error {{cannot perform a tail call from this return statement}}
}
int uses = instance(1) + instance(1L) + with_variable<int>(1) + with_variable<Destroyed>(1);

constexpr int count(int n) {
  if (!n)
    return 7;
  TAIL return count(n - 1);
}
static_assert(count(3) == 7);
constexpr int &last(int &x, int n) {
  if (!n)
    return x;
  TAIL return last(x, n - 1);
}
constexpr int changes() {
  int i = 5;
  last(i, 2) = 6;
  return i;
}
static_assert(changes() == 6);
