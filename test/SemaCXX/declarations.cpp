// Rules for declarations.
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace exceptions {
void f() noexcept;
void f(); // expected-error {{'f' is missing exception specification 'noexcept'}}
void g();
void g() noexcept; // expected-error {{exception specification in declaration does not match previous declaration}}
void h() throw(int); // expected-error {{ISO C++17 does not allow dynamic exception specifications}}
struct A {
  void f() noexcept;
  void g();
  virtual void h() noexcept;
  virtual ~A();
  void operator delete(void *);
};
void A::f() {} // expected-error {{'f' is missing exception specification 'noexcept'}}
void A::g() noexcept {} // expected-error {{exception specification in declaration does not match previous declaration}}
void A::operator delete(void *) noexcept {}
struct B : A {
  void h(); // expected-error {{exception specification of overriding function is more lax than base version}}
  ~B() noexcept(false); // expected-error {{exception specification of overriding function is more lax than base version}}
};
extern "C" void memory(int);
extern "C" void memory(int) noexcept; // expected-error {{exception specification in declaration does not match previous declaration}}
} // namespace exceptions

namespace functions {
union U {
  virtual void f(); // expected-error {{unions cannot have virtual functions}}
};
int operator+(int, int); // expected-error {{overloaded 'operator+' must have at least one parameter of class or enumeration type}}
struct C {
  C() &; // expected-error {{ref-qualifier '&' is not allowed on a constructor}}
  ~C() &&; // expected-error {{ref-qualifier '&&' is not allowed on a destructor}}
  template <class T> virtual void f(); // expected-error {{'virtual' cannot be specified on member function templates}}
  C(int) const; // expected-error {{'const' qualifier is not allowed on a constructor}}
  static void s() const; // expected-error {{static member function cannot have 'const' qualifier}}
  virtual static void v(); // expected-error {{'virtual' can only appear on non-static member functions}}
  int operator new(unsigned long); // expected-error {{'operator new' must return type 'void *'}}
  void operator delete(int); // expected-error {{1st parameter of 'operator delete' must have type 'void *'}}
  void operator[](int, int = 3); // expected-error {{overloaded 'operator[]' cannot have a defaulted parameter before C++23}} expected-error {{overloaded 'operator[]' cannot have more than one parameter before C++23}}
  C operator++(float); // expected-error {{parameter of overloaded post-increment operator must have type 'int' (not 'float')}}
  bool operator!(int); // expected-error {{overloaded 'operator!' must be a unary operator (has 2 parameters)}}
  static int operator+(C); // expected-error {{overloaded 'operator+' cannot be a static member function}}
};
void operator=(C, C); // expected-error {{overloaded 'operator=' must be a non-static member function}}
const void nonmember() const; // expected-error {{non-member function cannot have 'const' qualifier}}
void parameters(int operator+); // expected-error {{'operator+' cannot be the name of a parameter}}
void no_default(int = 1, int); // expected-error {{missing default argument on parameter}}
void again(int = 1);
void again(int = 1); // expected-error {{redefinition of default argument}}
void of_void(int, void); // expected-error {{'void' must be the first and only parameter if specified}}
int returns_function()(); // expected-error {{function cannot return function type 'int ()'}}
int returns_array()[3]; // expected-error {{function cannot return array type 'int[3]'}}
typedef void V;
int no_parameters(V);
int no_default_name(const void); // expected-error {{'void' as parameter must not have type qualifiers}}
inline int main_like;
void literal() {
  extern int n = 3; // expected-error {{declaration of block scope identifier with linkage cannot have an initializer}}
  void inner() {} // expected-error {{function definition is not allowed here}}
  inline int k; // expected-error {{inline declaration of 'k' not allowed in block scope}}
}
} // namespace functions

namespace literals {
int operator""_a(const wchar_t *); // expected-error {{invalid literal operator parameter type 'const wchar_t *', did you mean 'const char *'?}}
int operator""_b(int); // expected-error {{invalid literal operator parameter type 'int'}}
int operator""_c(); // expected-error {{non-template literal operator must have one or two parameters}}
int operator""_d(const char *, int); // expected-error {{invalid literal operator parameter type 'int'}}
extern "C" int operator""_e(const char *); // expected-error {{literal operator must have C++ linkage}}
int operator""_f(const char *, unsigned long);
struct S {
  int operator""_g(char); // expected-error {{literal operator 'operator""_g' must be in a namespace or global scope}}
};
} // namespace literals

namespace members {
struct A {
  static int a = 1; // expected-error {{non-const static data member must be initialized out of line}}
  static const float b = 1; // expected-error {{in-class initializer for static data member of type 'const float' requires 'constexpr' specifier}}
  static const int c = 1;
  auto d = 1; // expected-error {{'auto' not allowed in non-static struct member}}
  register int e; // expected-error {{storage class specified for a member declaration}}
  extern int f; // expected-error {{storage class specified for a member declaration}}
  constexpr int g = 1; // expected-error {{non-static data member cannot be constexpr; did you intend to make it}}
  mutable const int h; // expected-error {{'mutable' and 'const' cannot be mixed}}
  mutable int &i; // expected-error {{'mutable' cannot be applied to references}}
  static constexpr int j; // expected-error {{constexpr variable 'j' must be initialized by a constant expression}}
  virtual int k; // expected-error {{'virtual' can only appear on non-static member functions}}
  explicit void l(); // expected-error {{'explicit' can only be applied to a constructor or conversion function}}
  int m;
  int m; // expected-error {{duplicate member 'm'}}
  void n();
  int n; // expected-error {{duplicate member 'n'}}
  void o();
  void o(); // expected-error {{class member cannot be redeclared}}
};
mutable int outside; // expected-error {{'mutable' can only be applied to member variables}}
auto int automatic; // expected-error {{illegal storage class on file-scoped variable}}
void f() {
  struct L {
    static int s; // expected-error {{static data member 's' not allowed in local struct 'L'}}
    template <class T> void t(); // expected-error {{templates cannot be declared inside of a local class}}
  };
  template <class T> struct U; // expected-error {{templates can only be declared in namespace or class scope}}
}
struct Base {};
struct Twice : Base, Base {}; // expected-error {{specified more than once as a direct base class}}
struct Itself : Itself {}; // expected-error {{base class has incomplete type}}
struct Reference {
  int &r;
  Reference() : r(1) {} // expected-error {{non-const lvalue reference to type 'int' cannot bind to a temporary of type 'int'}}
  Reference(int) {} // expected-error {{constructor for 'members::Reference' must explicitly initialize the reference member 'r'}}
};
} // namespace members

// Bodies of friends that nothing calls, destructors by name.
struct WithFriend {
  int j;
  friend int friend_body() { return j; } // expected-error {{invalid use of non-static data member 'j'}}
  friend bool operator<(const WithFriend &, const WithFriend &) = default;
  ~WithFriend();
};
auto address = &WithFriend::~WithFriend; // expected-error {{taking the address of a destructor}}
template <class T> void destroy(T *t) {
  t->~T();
  t->template ~T(); // expected-error {{'template' keyword not permitted in destructor name}}
}
namespace using_if_exists_test {
namespace U {
int present();
}
using U::missing __attribute__((__using_if_exists__));
using U::missing2 [[clang::using_if_exists]];
using U::present __attribute__((__using_if_exists__));
using U::missing3; // expected-error {{no member named 'missing3' in namespace}}
int ok = present();
template <class T> struct D : T {
  using T::m [[clang::using_if_exists]];
  using typename T::type __attribute__((using_if_exists));
};
struct Without {};
struct With { int m(); using type = int; };
D<Without> without;
D<With>::type with = D<With>().m();
template <class T> concept HasM = requires(T t) { t.m(); };
static_assert(HasM<D<With>> && !HasM<D<Without>>);
} // namespace using_if_exists_test
// The members decide for a destructor without an exception specification.
struct ThrowingEnd { ~ThrowingEnd() noexcept(false); };
struct QuietBase { virtual ~QuietBase(); };
struct ImplicitEnd : QuietBase { ThrowingEnd t; }; // expected-error {{more lax}}
struct WrittenEnd : QuietBase { ThrowingEnd t; ~WrittenEnd() override; }; // expected-error {{more lax}}
struct QuietEnd : QuietBase { ThrowingEnd t; ~QuietEnd() noexcept; };
template <class T> struct EndOf : QuietBase { T t; };
EndOf<QuietBase> quiet_end;

// Only a member function has a cv-qualifier or ref-qualifier, so a parameter cannot be a pointer to such a function.
using ConstFunction = int() const;
void qualified_parameter(ConstFunction); // expected-error {{non-member function of type}}
struct QualifiedParameter { void f(int() &&); }; // expected-error {{non-member function}}
template <class T> void unqualified_parameter(T);
template <class T> using WithParameter = void(T);
WithParameter<ConstFunction> *with_parameter = &unqualified_parameter<ConstFunction>;

// An array without elements is an extension that only substitution in an immediate context refuses.
template <class T, int N> using ArrayOf = T[N];
template <int N> int elements[N]; // expected-error {{array with a negative size}}
template <class... T> ArrayOf<int, sizeof...(T)> as_many;
template <int N> int only_required[N];
template <int N> concept HasElements = requires { only_required<N>; };
int *no_elements = elements<0>, *none = as_many<>;
int *negative = elements<-1>; // expected-note {{in instantiation of}}
static_assert(HasElements<1> && !HasElements<0>);

// Member functions of a class with the same type differ in their requires-clauses.
namespace constrained_members {
template <class T> concept Any = true;
template <class T> concept Four = sizeof(T) == 4;
template <class T> struct A {
  int f() requires Any<T>;
  int f() requires Four<T>;
  static int g() requires Any<T>;
  static int g() requires (Any<T> && Four<T>);
};
int (A<int>::*ambiguous)() = &A<int>::f; // expected-error {{is ambiguous}}
int (A<char>::*only)() = &A<char>::f;
int (*more_constrained)() = &A<int>::g;
template <class T, class U> struct B {
  void f() requires Any<T>;
  void f() requires Any<U>;
  void f() const requires Any<T>;
  void f() requires Any<T>; // expected-error {{class member cannot be redeclared}}
  B() requires Any<T>;
  B();
  B() requires Any<T>; // expected-error {{constructor cannot be redeclared}}
};
B<int, int> *same_after_substitution; // The clauses are still others.
int size = sizeof(*same_after_substitution);
} // namespace constrained_members
