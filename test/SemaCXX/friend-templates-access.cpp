// The template that a friend declaration names has access, and no other of its name
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <class T> int a(T);
template <class T> int a(T *);
template <class T> int b();
namespace N {
template <class T> int m(T);
template <class T> int m(T *);
template <class T> int k();
inline namespace I {
template <class T> int p(T);
template <class T> int p(T *);
} // namespace I
} // namespace N
namespace U {
using namespace N;
using N::m;
} // namespace U
class X {
  static int secret;
  template <class T> friend int ::a(T);
  template <class T> friend int ::b();
  template <class T> friend int N::m(T);
  template <class T> friend int N::k();
  template <class T> friend int N::p(T);
};
template <class U> class Y {
  static int secret;
  template <class T> friend int ::a(T);
  template <class T> friend int ::b();
  template <class T> friend int N::m(T);
  template <class T> friend int N::k();
  template <class T> friend int N::p(T);
};
template <class T> int a(T) { return Y<int>::secret; }
template <class T> int b() { return Y<int>::secret; }
template <class T> int N::m(T) { return Y<int>::secret; }
template <class T> int N::k() { return Y<int>::secret; }
template <class T> int N::p(T) { return Y<int>::secret; }
int z = a(1) + b<int>() + N::m(1) + N::k<int>() + N::p(1);
template <class T> int a(T *) { return Y<int>::secret; } // expected-error {{'secret' is a private member of 'Y<int>'}}
template <class T> int N::m(T *) { return Y<int>::secret; } // expected-error {{'secret' is a private member of 'Y<int>'}}
template <class T> int N::p(T *) { return Y<int>::secret; } // expected-error {{'secret' is a private member of 'Y<int>'}}
int y = a(&z) + N::m(&z) + N::p(&z);
