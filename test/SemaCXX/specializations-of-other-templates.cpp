// The name of a specialization stands for a template of another kind
// RUN: %S/Inputs/verify.py %s -std=c++17 -fnew-frontend
template <class T> struct C { void h(); };
template <class T> int C<T *> = 1; // expected-error {{no variable template matches partial specialization}}
template <class T> int C<T> = 1; // expected-error {{no variable template matches partial specialization}}
template <> int C<int> = 1; // expected-error {{no variable template matches specialization}}
template <class T> void f();
template <> int f<int> = 1; // expected-error {{no variable template matches specialization}}
template <class T> struct f<T *> {}; // expected-error {{identifier followed by '<' indicates a class template specialization but 'f' refers to a function template}}
template <class T> int v;
template <> int v<int> = 1;
template <class T> struct v<T *> {}; // expected-error {{identifier followed by '<' indicates a class template specialization but 'v' refers to a variable template}}
template <> struct v<char> {}; // expected-error {{identifier followed by '<' indicates a class template specialization but 'v' refers to a variable template}}
template <class T> using A = T;
template <> int A<int> = 1; // expected-error {{no variable template matches specialization}}
