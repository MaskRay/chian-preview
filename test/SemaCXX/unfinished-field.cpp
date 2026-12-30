// An error in the declaration of a member leaves it without a scope.
// RUN: %S/Inputs/verify.py %s
template <class> class C {
  template <unsigned> using R = // expected-error 0+ {{}}
}                                    // expected-error 1+ {{}}
typedef C<int> D; D d =;             // expected-error 1+ {{}}
static_assert(d                      // expected-error 0+ {{}} expected-note 0+ {{}}
