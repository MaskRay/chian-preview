// Uses of deleted functions.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct R {
  int &r;
};
struct A {
  A() = delete;
  A(int);
  A(const A &) = delete;
  A &operator=(const A &) = delete;
  ~A() = delete;
  void f() = delete;
  static void g() = delete;
  int operator+(int) = delete;
  operator int() = delete;
  void operator()() = delete;
  int operator[](int) = delete;
};
struct M {
  A a;
};
struct C {
  C(const C &) = delete;
  C();
  C &operator=(C &&);
};
struct D : C {};
struct U {
  union {
    C c;
  };
};
struct N {
  N(int);
};
struct O : N {};
void f() = delete;
void f(int) = delete;
void h(C);
void f(A &a, M &m, C &c, D &d, R &r, U &u) {
  f(); // expected-error {{call to deleted function 'f'}}
  f(1); // expected-error {{call to deleted function 'f'}}
  void (*p)() = f; // expected-error {{attempt to use a deleted function}}
  a + 1; // expected-error {{overload resolution selected deleted operator '+'}}
  int i = a; // expected-error {{conversion function from 'A' to 'int' invokes a deleted function}}
  a[1]; // expected-error {{overload resolution selected deleted operator '[]'}}
  A a1; // expected-error {{call to deleted constructor of 'A'}}
  a = a; // expected-error {{overload resolution selected deleted operator '='}}
  new A; // expected-error {{call to deleted constructor of 'A'}}
  new A(1);
  C c1(c); // expected-error {{call to deleted constructor of 'C'}}
  C c2 = c; // expected-error {{call to deleted constructor of 'C'}}
  h(c); // expected-error {{call to deleted constructor of 'C'}}
  c = c; // expected-error {{object of type 'C' cannot be assigned because its copy assignment operator is implicitly deleted}}
  D d1(d); // expected-error {{call to implicitly-deleted copy constructor of 'D'}}
  d = d; // expected-error {{object of type 'D' cannot be assigned because its copy assignment operator is implicitly deleted}}
  m = m; // expected-error {{object of type 'M' cannot be assigned because its copy assignment operator is implicitly deleted}}
  M *m1 = new M(m); // expected-error {{call to implicitly-deleted copy constructor of 'M'}}
  delete &a; // expected-error {{attempt to use a deleted function}}
  delete &m; // expected-error {{attempt to use a deleted function}}
  O o; // expected-error {{call to implicitly-deleted default constructor of 'O'}}
  R r1; // expected-error {{call to implicitly-deleted default constructor of 'R'}}
  r = r; // expected-error {{object of type 'R' cannot be assigned because its copy assignment operator is implicitly deleted}}
  U u1; // expected-error {{call to implicitly-deleted default constructor of 'U'}}
  U u2(u); // expected-error {{call to implicitly-deleted copy constructor of 'U'}}
  u = u; // expected-error {{object of type 'U' cannot be assigned because its copy assignment operator is implicitly deleted}}
  throw c; // expected-error {{call to deleted constructor of 'C'}}
}
C ff(C &c) { return c; } // expected-error {{call to deleted constructor of 'C'}}
struct T {
  A a;
  T() {} // expected-error {{call to deleted constructor of 'A'}}
};
// The copy constructor of a class with an rvalue reference is trivial but deleted, and its move constructor is not.
struct RValue { int &&r; };
RValue copy(RValue &v, RValue &&w) {
  RValue moved(static_cast<RValue &&>(v)), list{static_cast<RValue &&>(w)};
  RValue a = v; // expected-error {{call to implicitly-deleted copy constructor of 'RValue'}}
  RValue b{w}; // expected-error {{call to implicitly-deleted copy constructor of 'RValue'}}
  auto c = [v] {}; // expected-error {{call to implicitly-deleted copy constructor of 'RValue'}}
  return v; // expected-error {{call to implicitly-deleted copy constructor of 'RValue'}}
}
// [class.default.ctor]/2: the default constructor of a union with only const members is deleted.
namespace const_members {
union All { const int i; const long l[2]; };
union Some { const int i; long l; };
union Initialized { const int i = 1; };
union Provided { Provided() {} const int i; };
struct Anonymous { union { const int i; }; int j; };
struct Around { All a; };
union Empty {};
All all; // expected-error {{call to implicitly-deleted default constructor}}
Initialized initialized; // expected-error {{call to implicitly-deleted default constructor}}
Anonymous anonymous; // expected-error {{call to implicitly-deleted default constructor}}
Around around; // expected-error {{call to implicitly-deleted default constructor}}
Some some;
Provided provided;
Empty empty;
All aggregate{}, aggregate2 = {1};
Anonymous aggregate3{}, aggregate4 = {{1}, 2};
static_assert(!__is_constructible(All) && !__is_constructible(Anonymous) && __is_constructible(Some));
static_assert(__is_trivially_copyable(All));
} // namespace const_members
void sd1() = delete, sd2(); // expected-error {{'= delete' is a function definition and must occur in a standalone declaration}}
void sd3(), sd4() = delete; // expected-error {{'= delete' is a function definition and must occur in a standalone declaration}}
struct StandaloneDefault {
  StandaloneDefault &operator=(const StandaloneDefault &) = default, *p; // expected-error {{'= default' is a function definition and must occur in a standalone declaration}}
};


// Only the function that is declared alone can have a body.
int in_list(int), with_auto(auto) { return 1; } // expected-error 1+ {{expected}}
int in_list(), with_handler() try { return 1; } catch (...) { return 2; } // expected-error 1+ {{expected}}
int only_declared(), other_declared(), *a_variable = nullptr;
