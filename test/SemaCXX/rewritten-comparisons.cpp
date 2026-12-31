// x < y as (x <=> y) < 0, where the second operator is not rewritten again.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A {};
struct B {};
template <class L, class R> struct Op {
  L l;
  R r;
};
template <class T, class U> Op<T, U> operator<=>(T, U);
void endless(A a, B b) {
  a <=> b;
  a < b; // expected-error {{invalid operands to binary expression ('Op<A, B>' and 'int')}}
}
struct S {
  S(int);
  S operator<=>(const S &) const;
};
bool converted(S a, S b) { return a < b; } // expected-error {{invalid operands to binary expression ('S' and 'int')}}
struct C {
  C operator<=>(const C &) const;
};
bool operator<(C, int);
bool operator>(int, C);
struct D : C {
  int operator<=>(int) const;
};
bool valid(C a, C b, D d) { return a < b && d < 1 && 1 >= d; }

namespace several_candidates {
// The == with the operands turned around is better than !=, but not than the == itself.
struct A { template <class T> bool operator==(const T &) const; };
char operator!=(A &&, const A &); // expected-note 0+{{}}
struct B : A {};
B b;
bool turned = B() != b; // expected-error {{use of overloaded operator '!=' is ambiguous}}
bool plain = B() == b;
} // namespace several_candidates
