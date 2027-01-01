// Templates that are declared again, and what else has the name of one.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T> concept A = true; template <class T> struct A; // expected-error {{redefinition of 'A' as different kind of symbol}}
template <class T> void f(); template <class T> struct f; // expected-error {{redefinition of 'f' as different kind of symbol}}
template <class T> int v; template <class T> struct v; // expected-error {{redefinition of 'v' as different kind of symbol}}
int w; template <class T> struct w; // expected-error {{redefinition of 'w' as different kind of symbol}}
void g(); template <class T> struct g; // expected-error {{redefinition of 'g' as different kind of symbol}}
struct S; template <class T> struct S; // expected-error {{redefinition of 'S' as different kind of symbol}}
template <class T> struct U; struct U; // expected-error {{redefinition of 'U' as different kind of symbol}}
template <class T> using X = T; template <class T> struct X; // expected-error {{redefinition of 'X' as different kind of symbol}}
typedef int Y; template <class T> struct Y; // expected-error {{redefinition of 'Y' as different kind of symbol}}
enum E {}; template <class T> struct E; // expected-error {{redefinition of 'E' as different kind of symbol}}
enum { en }; template <class T> struct en; // expected-error {{redefinition of 'en' as different kind of symbol}}
namespace N {} template <class T> struct N; // expected-error {{redefinition of 'N' as different kind of symbol}}
template <class T> struct A1; int A1; // expected-error {{redefinition of 'A1' as different kind of symbol}}
template <class T> struct A2; void A2(); // expected-error {{redefinition of 'A2' as different kind of symbol}}
template <class T> struct A3; typedef int A3; // expected-error {{redefinition of 'A3' as different kind of symbol}}
template <class T> struct A4; enum A4 {}; // expected-error {{redefinition of 'A4' as different kind of symbol}}
template <class T> struct A5; template <class T> int A5; // expected-error {{redefinition of 'A5' as different kind of symbol}}
template <class T> struct A6; template <class T> void A6(); // expected-error {{redefinition of 'A6' as different kind of symbol}}
template <class T> struct A7; template <class T> using A7 = T; // expected-error {{redefinition of 'A7' as different kind of symbol}}
template <class T> struct A8; template <class T> concept A8 = true; // expected-error {{redefinition of 'A8' as different kind of symbol}}
template <class T> void A9(); int A9; // expected-error {{redefinition of 'A9' as different kind of symbol}}
template <class T> int A10; int A10; // expected-error {{redefinition of 'A10' as different kind of symbol}}
int A11; template <class T> int A11; // expected-error {{redefinition of 'A11' as different kind of symbol}}
int A12; template <class T> void A12(); // expected-error {{redefinition of 'A12' as different kind of symbol}}
void A13(); template <class T> int A13; // expected-error {{redefinition of 'A13' as different kind of symbol}}
int A14; template <class T> using A14 = T; // expected-error {{redefinition of 'A14' as different kind of symbol}}
struct A15; template <class T> void A15();
struct A16; template <class T> int A16; // expected-error {{redefinition of 'A16' as different kind of symbol}}
struct A17; template <class T> using A17 = T; // expected-error {{redefinition of 'A17' as different kind of symbol}}
struct A18; template <class T> concept A18 = true; // expected-error {{redefinition of 'A18' as different kind of symbol}}
template <class T> concept A19 = true; template <class T> int A19; // expected-error {{redefinition of 'A19' as different kind of symbol}}
template <class T> struct A1; template <class T, class U> struct A1 {}; // expected-error {{too many template parameters in template redeclaration}}
template <class T, class U> struct A2; template <class T> struct A2 {}; // expected-error {{too many template parameters in template redeclaration}}
template <class T> struct A3; template <int N> struct A3; // expected-error {{template parameter has a different kind in template redeclaration}}
template <class T> struct A4; template <template <class> class N> struct A4; // expected-error {{template parameter has a different kind in template redeclaration}}
template <class T> struct A5; template <class... T> struct A5; // expected-error {{template type parameter pack conflicts with previous template type parameter}}
template <int... T> struct A6; template <int T> struct A6; // expected-error 2 {{template parameter has a different kind in template redeclaration}}
template <template <class> class... T> struct A7; template <template <class> class T> struct A7; // expected-error 2 {{template parameter has a different kind in template redeclaration}}
template <template <class> class T> struct A8; template <template <class, class> class T> struct A8; // expected-error 2 {{template parameter has a different kind in template redeclaration}}
template <template <class> class T> struct A9; template <template <int> class T> struct A9; // expected-error 2 {{redefinition of 'A9' as different kind of symbol}}
template <int N> struct B1; template <long N> struct B1; // expected-error {{template non-type parameter has a different type 'long' in template redeclaration}}
template <int N> struct B2; template <const int N> struct B2;
typedef int Int; template <int N> struct B3; template <Int N> struct B3;
template <class T, T N> struct B4; template <class U, U N> struct B4;
template <class T, class U, T N> struct B5; template <class U, class T, T N> struct B5; // expected-error {{template non-type parameter has a different type '}}
template <class T, typename T::x N> struct B6; template <class U, typename U::x N> struct B6;
template <class T, T *N> struct B7; template <class U, U N> struct B7; // expected-error {{template non-type parameter has a different type '}}
template <auto N> struct B8; template <int N> struct B8; // expected-error {{template non-type parameter has a different type 'int' in template redeclaration}}
template <class T> concept C = sizeof(T) > 1; template <class T, class U> concept D = sizeof(T) > sizeof(U);
template <C T> struct E1; template <class T> struct E1; // expected-error {{type constraint differs in template redeclaration}}
template <class T> struct E2; template <C T> struct E2; // expected-error {{type constraint differs in template redeclaration}}
template <C T> struct E3; template <C U> struct E3;
template <D<int> T> struct E4; template <D<int> T> struct E4;
template <D<int> T> struct E5; template <D<long> T> struct E5; // expected-error {{type constraint differs in template redeclaration}}
template <class T, int N> concept OfInt = sizeof(T) >= N; template <class T, auto N> concept OfAuto = sizeof(T) >= N;
template <OfInt<4> T> struct SizedAgain1; template <OfInt<sizeof(int)> T> struct SizedAgain1;
template <OfInt<4> T> struct SizedAgain2; template <OfInt<5> T> struct SizedAgain2; // expected-error {{type constraint differs in template redeclaration}}
template <OfAuto<4> T> struct SizedAgain3; template <OfAuto<4u> T> struct SizedAgain3; // expected-error {{type constraint differs in template redeclaration}}
template <class T, D<T> U> struct E6; template <class U, D<U> T> struct E6;
template <class T> requires C<T> struct F1; template <class U> requires C<U> struct F1;
template <class T> requires C<T> struct F2; template <class U> requires (sizeof(U) > 1) struct F2; // expected-error {{requires clause differs in template redeclaration}}
template <class T> requires C<T> struct F3; template <class U> struct F3; // expected-error {{requires clause differs in template redeclaration}}
template <class T> struct F4; template <class U> requires C<U> struct F4; // expected-error {{requires clause differs in template redeclaration}}
template <C auto N> struct E7; template <D<int> auto N> struct E7; // expected-error {{type constraint differs in template redeclaration}}
template <C T> struct F5; template <class U> requires C<U> struct F5; // expected-error {{type constraint differs in template redeclaration}}
template <class T> requires (sizeof(T) > 1 && sizeof(T) < 5) struct F6; template <class U> requires (sizeof(U) > 1 && sizeof(U) < 5) struct F6;
template <class T> using G1 = T *; template <class T> using G1 = T *;
template <class T> using G2 = T *; template <class T> using G2 = T; // expected-error {{type alias template redefinition with different types ('}}
template <class T> using G3 = decltype(T() + 1); template <class U> using G3 = decltype(U() + 1);
template <class T> using G4 = typename T::type; template <class U> using G4 = typename U::type;
template <class T> using G5 = typename T::type; template <class U> using G5 = typename U::types; // expected-error {{type alias template redefinition with different types ('typename}}
template <class T> using G6 = A1<T>; template <class U> using G6 = A1<U>;
template <class T, class U> using G7 = T; template <class U> using G7 = U; // expected-error {{too few template parameters in template redeclaration}}
template <class T> extern int H1; template <int T> int H1 = 1; // expected-error {{template parameter has a different kind in template redeclaration}}
template <class T> extern int H2; template <class T, class U> int H2 = 1; // expected-error {{too many template parameters in template redeclaration}}
template <class T> extern int H3; template <class T> int H3 = 1;
template <class T> concept I1 = true; template <class T> concept I1 = true; // expected-error {{redefinition of 'I1'}}
template <class T> concept I2 = true; template <class T> concept I2 = false; // expected-error {{redefinition of concept 'I2' with different template parameters or requirements}}
template <class T> concept I3 = true; template <int T> concept I3 = true; // expected-error {{redefinition of concept 'I3' with different template parameters or requirements}}
template <class T> concept I4 = I1<T>; template <class U> concept I4 = I1<U>; // expected-error {{redefinition of 'I4'}}
template <C T> concept J1 = true; // expected-error {{concept cannot have associated constraints}}
template <class T> requires C<T> concept J2 = true; // expected-error {{concept cannot have associated constraints}}
template <class T> template <class U> concept J3 = true; // expected-error {{extraneous template parameter list in concept definition}}
template <> concept J4 = true; // expected-error {{concept template parameter list must have at least one parameter; explicit specialization of concepts is not allowed}}
struct K { template <class T> concept J5 = true; template <class T> struct L; template <class T> struct L {}; }; // expected-error {{concept declarations may only appear in global or namespace scope}}
template <class T> struct K::L<T *> {};
struct S1; union S1; union S2 {}; class S2; struct S3; class S3 {}; union U1; struct U1 *u1; template <class T> union U2; template <class T> class U2 {}; // expected-error {{use of 'S1' with tag type that does not match previous declaration}} // expected-error {{use of 'S2' with tag type that does not match previous declaration}} // expected-error {{use of 'U1' with tag type that does not match previous declaration}} // expected-error {{use of 'U2' with tag type that does not match previous declaration}}
template <class T> struct M { template <class U> struct N; template <class U> struct O; };
template <class T> template <class U> struct M<T>::N {};
template <class T> template <class U, class V> struct M<T>::O {}; // expected-error {{too many template parameters in template redeclaration}}
template <class T> template <int U> struct M<T>::O {}; // expected-error {{template parameter has a different kind in template redeclaration}}
template <class T> struct P1 { T a; }; template <class T, class U> struct P1 { T b; void f() { undeclared; } }; P1<int> p1 = {1}; int p2 = p1.a; // expected-error {{too many template parameters in template redeclaration}}
template <class T> int P2 = 1; template <int T> int P2 {2}; int p3 = P2<int>; // expected-error {{template parameter has a different kind in template redeclaration}}
// Other names for the same thing.
namespace n { template <class T> constexpr bool v = true; template <bool> struct S {}; template <class T> struct I {}; }
namespace m { using n::v; }
template <class T> using Same1 = n::S<m::v<T>>; template <class T> using Same1 = n::S<n::v<T>>;
template <class T> requires n::v<T> struct Same2; template <class U> requires m::v<U> struct Same2;
template <class T> requires requires { typename n::I<T>; } struct Same3; using n::I; template <class U> requires requires() { typename I<U>; } struct Same3;
struct Hidden { friend struct Friend; template <class T> friend struct FriendTemplate; }; struct Friend; template <class T> struct FriendTemplate {};
struct Both; void Both(); template <class T> void Both(T);
class Friendly { typedef int Private; template <int> friend struct OfFriend; }; template <Friendly::Private> struct OfFriend {};
// Friends, and members of class templates
template <class T> requires true struct K1 {
  template <class U> friend struct K1; // expected-error {{requires clause differs in template redeclaration}}
};
K1<int> k1; // expected-note {{in instantiation of}}
template <C T> struct K2 {
  template <class U> friend struct K2; // expected-error {{type constraint differs in template redeclaration}}
};
K2<int> k2; // expected-note {{in instantiation of}}
template <class T, D<T> U> requires C<U> struct K3 {
  template <class X, D<X> Y> requires C<Y> friend struct K3;
};
K3<char, int> k3;
template <class T> struct K4 {
  template <class U> struct A1 {};
  template <class U> struct A2 {};
  template <C U> struct A3;
  template <class U> requires C<U> struct A4;
  template <class U> requires C<U> struct A5;
};
template <> template <class U> requires C<U> struct K4<int>::A1 {}; // expected-error {{requires clause differs in template redeclaration}}
template <> template <class U> requires C<U> struct K4<int>::A2<U *> {};
template <> template <class U> struct K4<int>::A3 {}; // expected-error {{type constraint differs in template redeclaration}}
template <class T> template <class U> struct K4<T>::A4 {}; // expected-error {{requires clause differs in template redeclaration}}
template <class T> template <class U> requires C<U> struct K4<T>::A5 {};
