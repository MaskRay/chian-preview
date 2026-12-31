// Declarations of members that nothing names.
// RUN: %S/Inputs/verify.py %s
namespace alias {
template <class T> struct X { using type = int; using other = typename T::foo; }; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
X<int>::type i;
} // namespace alias
namespace constructor {
template <class T> struct X { X(typename T::foo, int); }; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
int j = sizeof(X<int>);
} // namespace constructor
namespace enumeration {
template <class T> struct X { using type = int; enum E { e = T::foo }; }; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
X<int>::type i;
} // namespace enumeration
namespace operators {
template <class T> struct X { using type = int; typename T::foo operator+(int); }; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
X<int>::type i;
} // namespace operators
namespace parameter {
template <class T> struct X { using type = int; void f(typename T::foo); }; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
X<int>::type i;
} // namespace parameter
namespace result {
template <class T> struct X { using type = int; typename T::foo f(); }; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
X<int>::type i;
} // namespace result
namespace static_member {
template <class T> struct X { using type = int; static T s[-1]; }; // expected-error {{declared as an array with a negative size}}
X<int>::type i;
} // namespace static_member
namespace of_void {
template <class T> struct X { using type = int; void f(T); }; // expected-error {{argument may not have 'void' type}}
X<void>::type i;
} // namespace of_void

// Nothing names the members of these instances.
struct HasX { typedef int X; enum { n = 2 }; };
template <class T> struct U1 {
  typedef typename T::X A; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
U1<int> u1; // expected-note {{in instantiation of}}
U1<HasX> u1_x;
template <class T> struct U2 {
  using A = T &; // expected-error {{cannot form a reference to 'void'}}
};
U2<void> u2; // expected-note {{in instantiation of}}
template <class T> struct U3 {
  enum { e = T::n }; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
U3<int> u3; // expected-note {{in instantiation of}}
U3<HasX> u3_x;
template <class T> struct U4 {
  template <class U> void f(U, typename T::X); // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
U4<int> u4; // expected-note {{in instantiation of}}
template <class T> struct U5 {
  template <class U> static typename T::X v; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
U5<int> u5; // expected-note {{in instantiation of}}
template <class T> struct U6 {
  template <class U> using A = typename T::X; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
};
U6<int> u6; // expected-note {{in instantiation of}}
template <class T> struct U7 {
  typedef T *__restrict A;
  typedef T __restrict B; // expected-error {{restrict requires a pointer or reference ('int' is invalid)}}
};
U7<int> u7; // expected-note {{in instantiation of}}
template <class T> void local() {
  struct L {
    typedef typename T::X A; // expected-error {{type 'int' cannot be used prior to '::' because it has no members}}
  };
}
template void local<int>(); // expected-note {{in instantiation of}}
// What the class does not need for itself
template <class T> struct U8 {
  struct Inner { typedef typename T::X A; };
  enum class E { e = T::n };
  template <class U> struct I { typedef typename T::X A; };
  void f() noexcept(T::n);
  template <class U> using A = typename U::X;
  template <class U, class V = typename U::X> static constexpr U v = V();
  template <class U> T g(U) const;
};
U8<int> u8;
U8<void> u8_void;
