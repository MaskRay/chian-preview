// A concept in a requires-clause and "auto" behind it are no placeholder.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <class T> concept C = sizeof(T) == 4;
template <class T, class U> concept Same = __is_same(T, U);
template <class T> requires C<T> auto f(T x) { return x; }
template <class T> requires Same<T, long> && C<T *> || C<T> auto g(T x) { return x; }
struct S {
  template <class T> requires C<T> auto operator()(T x) { return x; }
};
static_assert(sizeof(f(1)) + sizeof(g(1)) + sizeof(S()(1)) == 12);
C auto x = f(1);
C auto y = f(1L); // expected-error {{no matching function for call to 'f'}}
