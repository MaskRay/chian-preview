// An explicit instantiation makes the members that have a definition by then. The others can still be specialized.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <int N> struct A {
  int undefined() const;
  int later() const;
  int defined() const { return 1; }
  static int data, data2;
  struct M;
  struct M2 {
    int i;
  };
};
template <int N> int A<N>::data2 = 1;
template struct A<3>;
template <> int A<3>::undefined() const { return 2; }
template <int N> int A<N>::later() const { return 3; }
template <> int A<3>::later() const { return 4; }
template <> int A<3>::defined() const { return 5; } // expected-error {{explicit specialization of 'defined' after instantiation}}
template <> int A<3>::data = 6;
template <> int A<3>::data2 = 7; // expected-error {{explicit specialization of 'data2' after instantiation}}
template <> struct A<3>::M {
  int j;
};
template <> struct A<3>::M2 { // expected-error {{explicit specialization of 'M2' after instantiation}}
  int j;
};

A<5> a5;
template <> int A<5>::defined() const { return 9; }
template <> int A<5>::undefined() const { return 9; }

extern template struct A<6>;
template <> int A<6>::defined() const { return 9; } // expected-error {{explicit specialization of 'defined' after instantiation}}
template <> int A<6>::undefined() const { return 9; } // expected-error {{explicit specialization of 'undefined' after instantiation}}

namespace N {
template <class T> struct S {
  struct I {
    int i;
  };
  int i;
};
S<int> s;
S<int>::I i;
} // namespace N
template <> struct N::S<int> {}; // expected-error {{explicit specialization of 'N::S<int>' after instantiation}}
template <> struct N::S<int>::I {}; // expected-error {{explicit specialization of 'I' after instantiation}}
