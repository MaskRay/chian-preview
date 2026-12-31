// Where the parameter of the object can be
// RUN: %S/Inputs/verify.py %s -std=c++23
struct A {
  void f1(this A, A);
  void f2(A, this A); // expected-error {{an explicit object parameter can only appear as the first parameter of the function}}
  void f3(this A) const; // expected-error {{explicit object member function cannot have 'const' qualifier}}
  void f4(this A = A()); // expected-error {{the explicit object parameter cannot have a default argument}}
  static void f5(this A); // expected-error {{an explicit object parameter cannot appear in a static function}}
  virtual void f6(this A); // expected-error {{an explicit object parameter cannot appear in a virtual function}}
  template <class T> void f7(this T &&, int = 1);
  friend void f8(this A); // expected-error {{an explicit object parameter cannot appear in a non-member function}}
  void operator()(this A);
  operator int(this A);
};
void A::f1(this A, A) {}
struct B {
  B(this B &); // expected-error {{an explicit object parameter cannot appear in a constructor}}
  ~B(this B &); // expected-error 1+ {{destructor}}
};
void f9(this int); // expected-error {{an explicit object parameter cannot appear in a non-member function}}
template <class T> concept C1 = requires(this T t) { t; }; // expected-error {{a requires expression cannot have an explicit object parameter}}
auto l1 = [](this auto, int) {};
auto l2 = [](int, this auto) {}; // expected-error {{an explicit object parameter can only appear as the first parameter of the lambda}}
