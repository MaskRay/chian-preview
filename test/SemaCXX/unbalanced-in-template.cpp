// RUN: %S/Inputs/verify.py %s
template <class T> struct A { int f( { }; // expected-error 1+ {{}}
