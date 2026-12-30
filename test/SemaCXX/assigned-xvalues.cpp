// What an rvalue reference refers to is assigned only through its name.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
struct M {
  int &&operator*() const;
  M &&move();
  M operator=(int) &&;
  int i, a[2];
};
int &&r();
int *&&pointer();
void f(M m, int *p, int &l) {
  *m = 1;                         // expected-error {{expression is not assignable}}
  r() += 1;                       // expected-error {{expression is not assignable}}
  ++r();                          // expected-error {{expression is not assignable}}
  m.move().i = 1;                 // expected-error {{expression is not assignable}}
  m.move().a[0] = 1;              // expected-error {{expression is not assignable}}
  pointer() = p;                  // expected-error {{expression is not assignable}}
  (l ? r() : r()) = 1;            // expected-error {{expression is not assignable}}
  static_cast<int &&>(l) = 1;     // expected-error {{expression is not assignable}}
  int &&n = r();
  n = 1, ++n, *pointer() = 1, m.move() = 1, M() = 1;
}
template <class T> concept Assignable = requires(T &&t) { static_cast<T &&>(t) = 1; };
static_assert(!Assignable<int> && Assignable<int &> && Assignable<M>);
