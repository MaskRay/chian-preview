// The size of a class.
// RUN: %S/Inputs/verify.py %s
template <class T> struct X { using type = int; T m[1ull << 59]; T n[1ull << 59]; T o[1ull << 59]; T p[1ull << 59]; }; // expected-error 1+ {{too large}}
X<int> i;
template <class T> struct Y { T m[1ull << 60]; }; // expected-error {{is too large}}
int j = sizeof(Y<char>);
