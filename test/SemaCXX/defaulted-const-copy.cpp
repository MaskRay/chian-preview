// An explicit X(const X &) = default where the implicit one takes X &, before C++20.
// RUN: %S/Inputs/verify.py %s -std=c++17
struct NonConstCopy {
  NonConstCopy();
  NonConstCopy(NonConstCopy &);
  template <class... A> explicit NonConstCopy(A &&...);
};
struct Base : NonConstCopy {
  Base(const Base &) = default; // expected-error {{requires it to be non-const}}
};
