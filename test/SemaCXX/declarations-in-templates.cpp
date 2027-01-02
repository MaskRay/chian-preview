// RUN: %S/Inputs/verify.py %s -std=c++14
// Exceptions of members of templates, deleted deallocation, declarations in templates, casts
struct Base {
  virtual void f() throw();
  virtual void g() throw(int);
  virtual void h();
};
struct Der : Base {
  void f(); // expected-error {{exception specification of overriding function is more lax than base version}}
  void h() throw(int);
};
struct Der2 : Base {
  void f() throw(int); // expected-error {{exception specification of overriding function is more lax than base version}}
};
template <class T> struct DD {
  ~DD() throw(int);
  void m() noexcept;
  void n();
};
template <class T> DD<T>::~DD() noexcept {} // expected-error {{exception specification in declaration does not match previous declaration}}
template <class T> void DD<T>::m() {} // expected-error {{'m' is missing exception specification 'noexcept}}
template <class T> void DD<T>::n() noexcept {} // expected-error {{exception specification in declaration does not match previous declaration}}
struct Dp {
  operator int() const;
};
struct Conv {
  template <class T, class = typename T::q> operator T();
};
struct Conv3 {
  template <class T = int> operator T();
};
struct NewD {
  void *operator new(__SIZE_TYPE__);
  void operator delete(void *) = delete;
};
void nd() { new NewD; } // expected-error {{attempt to use a deleted function}}
struct NewE {
  ~NewE() = delete;
};
void ne() {
  new NewE;
  new NewE[3]; // expected-error {{attempt to use a deleted function}}
}
struct NewF {
  void *operator new(__SIZE_TYPE__, int);
  void operator delete(void *, int) = delete;

private:
  void operator delete(void *);
};
void nf(NewF *p) {
  new (1) NewF; // expected-error {{attempt to use a deleted function}}
  delete p; // expected-error {{'operator delete' is a private member of 'NewF}}
}
struct PlD {
  void *operator new(__SIZE_TYPE__, __SIZE_TYPE__);
  void operator delete(void *, __SIZE_TYPE__);
};
void pd() { new (123) PlD; } // expected-error {{'new' expression with placement arguments refers to non-placement 'operator delete}}
template <class T> struct VT {
  template <class C> virtual void g(C); // expected-error {{'virtual' cannot be specified on member function templates}}
  virtual void ok();
};
struct VT2 {
  template <class C> virtual void g(C); // expected-error {{'virtual' cannot be specified on member function templates}}
};
template <int A, int B> void map(int (&)[A], int (&)[B]);
template void map<1, 2>(int (&)[1], int (&)[2]); // expected-error {{explicit instantiation of undefined function template 'map}}
template <int N> struct Num {
  enum { v = N };
};
template <short S> void sh(Num<S>);
template <int I> void in(int (&)[I]);
template <short I> void in2(int (&)[I]);
void ded(Num<100000> n, Num<3> m, int (&a)[100000]) {
  sh(n); // expected-error {{no matching function for call to 'sh}}
  in(a);
  in2(a); // expected-error {{no matching function for call to 'in2}}
}
template <class T> void depdecl() {
  T & x1; // expected-error {{declaration of reference variable 'x1' requires an initializer}}
  T x2[]; // expected-error {{definition of variable with array type needs an explicit size or an initializer}}
  const T x3;
  T x4[2];
  extern T &x5;
  T &&x6; // expected-error {{declaration of reference variable 'x6' requires an initializer}}
  extern T x7[];
}
struct TT {
  struct In;
  void f();
};
struct TT::In; // expected-error {{forward declaration of struct cannot have a nested name specifier}}
class TT::In; // expected-error {{forward declaration of class cannot have a nested name specifier}}
struct TT::Un; // expected-error {{forward declaration of struct cannot have a nested name specifier}} expected-error {{no struct named 'Un' in 'TT}}
struct TT::In {};
void sasf() {
  for (static_assert(true);;) { // expected-error {{expected expression}}
  }
  for (typedef int I; I i = 0;) {
  }
  for (using I = int; I i = 0;) {
  }
}
char *s1 = "a";
char *s2 = u8"a"; // expected-error {{cannot initialize a variable of type 'char *' with an lvalue of type 'const char[2]}}
void strs(char *a, wchar_t *w, char16_t *u) {
  a = u8"x"; // expected-error {{assigning to 'char *' from incompatible type 'const char[2]}}
  a = "x";
  w = L"a";
  u = u"a"; // expected-error {{assigning to 'char16_t *' from incompatible type 'const char16_t[2]}}
  a = L"x"; // expected-error {{assigning to 'char *' from incompatible type 'const wchar_t[2]}}
  const char *c = L"x"; // expected-error {{cannot initialize a variable of type 'const char *' with an lvalue of type 'const wchar_t[2]}}
}
void ptrs(int *p) {
  char c = (char)p; // expected-error {{cast from pointer to smaller type 'char' loses information}}
  int i = (int)p; // expected-error {{cast from pointer to smaller type 'int' loses information}}
  long l = (long)p;
  bool b = (bool)p;
  short s = reinterpret_cast<short>(p); // expected-error {{cast from pointer to smaller type 'short' loses information}}
}
template <class T> struct VT3 {
  template <class U> struct In : virtual T {
    virtual void f(U);
  };
  template <class U> void ok(U);
};
// The types in throw() are the same in every declaration, in any order.
namespace throws {
void s() throw(int, char *), s() throw(char *, const int, int), t() throw(int), u() throw(int), v();
void t() throw(char); // expected-error {{exception specification in declaration does not match previous declaration}}
void u();             // expected-error {{'u' is missing exception specification 'throw(int)'}}
void v() throw(int);  // expected-error {{exception specification in declaration does not match previous declaration}}
template <class T> struct I {
  void f() throw(T);
  void g() throw(T);
};
template <class T> void I<T>::f() throw(T) {}
template <> void I<int>::f() throw(int) {}
template <> void I<int>::g() throw(float) {} // expected-error {{exception specification in declaration does not match previous declaration}}
} // namespace throws
// Old programs say what operator new throws.
namespace std {
class bad_alloc {};
} // namespace std
void *operator new(decltype(sizeof(0))) throw(std::bad_alloc);
void *operator new[](decltype(sizeof(0)));
void *operator new[](decltype(sizeof(0))) throw(std::bad_alloc);
void *operator new(decltype(sizeof(0)), int);
void *operator new(decltype(sizeof(0)), int) throw(int); // expected-error {{exception specification in declaration does not match previous declaration}}
// The body of an explicit specialization of a member is checked without a use: no template has it.
namespace members_of_instances {
template <int N> struct B { void f(); };
template <> inline void B<1>::f() { undeclared(); } // expected-error {{use of undeclared identifier 'undeclared'}}
// A specialized class is no instance either.
template <class T> struct S {
  struct I { void f(); };
};
template <> struct S<int> { void f(); };
inline void S<int>::f() { undeclared(); } // expected-error {{use of undeclared identifier 'undeclared'}}
template <> struct S<char>::I { void f(); };
inline void S<char>::I::f() { undeclared(); } // expected-error {{use of undeclared identifier 'undeclared'}}
} // namespace members_of_instances

// A noexcept-specifier that depends on no template parameter is checked without an instance.
namespace noexcept_specifiers {
int deleted() = delete; // expected-note 0+{{}}
int variable; // expected-note 0+{{}}
template <class> struct S {
  void f() noexcept(noexcept(deleted())); // expected-error {{call to deleted function 'deleted'}}
  void g() noexcept(variable); // expected-error {{noexcept specifier argument is not a constant expression}} expected-note 0+{{}}
  void h() noexcept(later);
  int *p() noexcept(noexcept(this->m));
  static constexpr bool later = true;
  int m;
};
template <class> void f() noexcept("") {} // expected-error {{conversion from 'const char[1]' to 'bool'}}
} // namespace noexcept_specifiers
