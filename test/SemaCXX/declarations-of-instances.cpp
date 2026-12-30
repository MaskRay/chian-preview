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
