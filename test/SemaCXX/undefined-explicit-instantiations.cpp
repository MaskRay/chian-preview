// RUN: %S/Inputs/verify.py %s -fnew-frontend
// An explicit instantiation needs a definition somewhere in the file.
template <class T> void f(T);
template void f(int); // expected-error {{explicit instantiation of undefined function template 'f'}}
template <class T> void g(T);
template void g(int);
template <class T> void g(T) {}
template <class T> void h(T);
extern template void h(int);
template <> void h(char);
template void h(char);
template <class T> struct A {
  void f();
  void g();
  template <class U> void t();
};
template void A<int>::f();        // expected-error {{explicit instantiation of undefined member function 'f' of class template 'A<int>'}}
template void A<int>::t<char>();  // expected-error {{explicit instantiation of undefined function template 't'}}
template struct A<char>;
