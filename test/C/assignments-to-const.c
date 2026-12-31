// A struct with a const member cannot be assigned to.
// RUN: %S/../SemaCXX/Inputs/verify.py %s
struct S {
  int x;
  const int c;
};
struct N {
  struct S s;
  int y;
};
void f(struct S *p, struct S s, struct N *q, struct N n) {
  s = *p;     // expected-error {{cannot assign to variable 's' with const-qualified data member 'c'}}
  *p = s;     // expected-error {{cannot assign to lvalue with const-qualified data member 'c'}}
  n = *q;     // expected-error {{cannot assign to variable 'n' with nested const-qualified data member 'c'}}
  q->s = s;   // expected-error {{cannot assign to non-static data member 's' with const-qualified data member 'c'}}
  q->s.c = 1; // expected-error {{cannot assign to non-static data member 'c' with const-qualified type 'const int'}}
  q->y = s.x = 1;
}
