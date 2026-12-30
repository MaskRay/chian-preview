// Friends that name a template of a namespace or class
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <int> void a(const void * = nullptr);
template <class T> void b();
template <class T> void c(T);
template <class T> T d(T, int);
template <class T, int N> void e(T (&)[N]);
template <class T> auto g(T t) -> decltype(t + 1);
template <class T>
  requires(sizeof(T) > 1)
void h(T);
void i(int);
namespace N {
template <class T> void m(T);
template <class T> struct S;
template <class T> void n(S<T>);
void o(int);
inline namespace I {
template <class T> void p(T);
}
} // namespace N
namespace M = N;
namespace U {
using N::m;
using namespace N;
} // namespace U
template <int> struct X {
  template <int> friend void ::a(const void *);
  template <class T> friend void ::b();
  template <class T> friend void ::c(T);
  template <class T, int N> friend void ::e(T (&)[N]);
  template <class T> friend auto ::g(T t) -> decltype(t + 1);
  template <class T>
    requires(sizeof(T) > 1)
  friend void ::h(T);
  friend void ::i(int);
  template <class T> friend void N::m(T);
  template <class T> friend void N::n(N::S<T>);
  template <class T> friend void M::m(T);
  template <class T> friend void N::p(T);
  friend void N::o(int);
};
X<1> x;
struct Y {
  template <int> friend void ::a(const void *);
  template <class T> friend void ::b();
  template <class T> friend void ::c(T);
  template <class T, int N> friend void ::e(T (&)[N]);
  template <class T> friend auto ::g(T t) -> decltype(t + 1);
  template <class T>
    requires(sizeof(T) > 1)
  friend void ::h(T);
  friend void ::i(int);
  template <class T> friend void N::m(T);
  template <class T> friend void N::n(N::S<T>);
  template <class T> friend void M::m(T);
  template <class T> friend void N::p(T);
  friend void N::o(int);
};
struct Z {
  template <int N> friend void ::b(); // expected-error {{friend declaration of 'b' does not match any declaration in the global namespace}}
  template <class T> friend void N::m(T *); // expected-error {{friend declaration of 'm' does not match any declaration in namespace 'N'}}
  template <class T> friend void ::c(T, T); // expected-error {{friend declaration of 'c' does not match any declaration in the global namespace}}
  friend void ::i(long); // expected-error {{friend declaration of 'i' does not match any declaration in the global namespace}}
  friend void N::o(long); // expected-error {{friend declaration of 'o' does not match any declaration in namespace 'N'}}
};
template <class> struct W {
  template <int N> friend void ::b();
  template <class T> friend void N::m(T *);
  template <class T> friend void ::c(T, T);
  friend void ::i(long); // expected-error {{friend declaration of 'i' does not match any declaration in the global namespace}}
  friend void N::o(long); // expected-error {{friend declaration of 'o' does not match any declaration in namespace 'N'}}
};
W<int> w;
namespace members {
struct B {
  template <class T> int f(T);
  template <class T> int f(T *);
  template <class T> int f(T) const;
  template <class T> B(T, int);
  template <class T> static int s(T);
};
template <class U> struct C {
  template <class T> int f(T);
  template <class T> int f(T, U);
};
class X {
  static int secret;
  template <class T> friend int B::f(T);
  template <class T> friend B::B(T, int);
  template <class T> friend int B::s(T);
  template <> template <class T> friend int C<int>::f(T, int);
};
template <class A> class Y {
  static int secret;
  template <class T> friend int B::f(T);
  template <class T> friend B::B(T, int);
  template <class T> friend int B::s(T);
  template <class T> friend int C<A>::f(T, A);
};
template <class T> int B::f(T) { return X::secret + Y<int>::secret; }
template <class T> int B::s(T) { return X::secret + Y<int>::secret; }
template <class T> B::B(T, int) { X::secret = 1; }
template <class U> template <class T> int C<U>::f(T, U) { return X::secret; }
B b(1, 2);
int z = b.f(1) + B::s(1) + C<int>().f(1, 1);
struct D {
  template <class T> friend int B::f(T, T); // expected-error {{friend declaration of 'f' does not match any declaration in 'members::B'}}
  template <class T> friend int B::s(T *); // expected-error {{friend declaration of 's' does not match any declaration in 'members::B'}}
  template <class T> friend int B::nothing(T *); // expected-error {{friend declaration of 'nothing' does not match any declaration in 'members::B'}}
};
} // namespace members
