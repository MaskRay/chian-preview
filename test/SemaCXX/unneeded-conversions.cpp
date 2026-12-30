// A conversion by a function is only looked for if no other candidate is better whatever it is.
// RUN: %S/Inputs/verify.py %s -fnew-frontend
// RUN: lamvil++ -fno-clang -fnew-frontend -fsyntax-only -DFITS -c %s
template <class T> struct Broken {
  typename T::type x; // expected-error {{'long'}}
  Broken(const T &);
};
struct A {
  operator int() const;
};

#ifdef FITS
// [temp.inst]/9: whether the class is instantiated is unspecified, as the choice does not depend on it.
void f(const A &, int);
void f(const Broken<int> &, long);
A operator+(const A &, const A &);
A operator+(const A &, const Broken<int> &);
void fits(A a) {
  f(a, 1);
  a = a + a;
}
#else
// The other function takes the first argument better.
struct FromA {
  FromA(const A &);
};
void g(const A &, const A &);
void g(A &, const FromA &);
void is_better_elsewhere(A a) { g(a, a); } // expected-error {{call to 'g' is ambiguous}}

// A builtin operator takes the int better.
A operator-(const A &, long);
A operator*(const A &, int);
void builtin(A a) {
  a - 1; // expected-error {{use of overloaded operator '-' is ambiguous}}
  a * 1;
}

// Nothing else fits.
void h(const FromA &);
void h(int *);
void h(const Broken<char *> &, int);
void is_needed(A a) { h(a); }

void k(const Broken<long> &);
void k(int *);
void looks_into_it(A a) { k(a); } // expected-error {{no matching function for call to 'k'}}
#endif
