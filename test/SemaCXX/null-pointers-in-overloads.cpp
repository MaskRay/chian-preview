// RUN: %S/Inputs/verify.py %s -std=c++20
// {} and nullptr are no pointers with qualifiers: nothing is better than something else.
struct M;
void pointer(const int *);
void pointer(int *);
void reference(const int *);
void reference(int *const &);
void references(const int *const &);
char references(int *const &);
void member(const int M::*);
void member(int M::*);
void function(void (*)());
char function(void (*)() noexcept);
void test(int *p, void (*f)() noexcept) {
  pointer({});         // expected-error {{ambiguous}}
  reference({});       // expected-error {{ambiguous}}
  references({});      // expected-error {{ambiguous}}
  references(nullptr); // expected-error {{ambiguous}}
  member({});          // expected-error {{ambiguous}}
  function({});        // expected-error {{ambiguous}}
  static_assert(sizeof(references(p)) == 1 && sizeof(references({p})) == 1 && sizeof(function(f)) == 1);
}
