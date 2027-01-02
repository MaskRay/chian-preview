// Initialization.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A {
  int a, b;
};
struct V {
  virtual void f() = 0;
};
struct P {
  P(int);

private:
  int p;

protected:
  int q;
};
struct R {
  int &r;
  const int c;
};
struct E1 {
  explicit E1(int);
  explicit E1(int, int);
};
void take(E1);
struct Agg {
  A a;
  int c[2];
};
struct M1 {
  int &r;
  M1() {} // expected-error {{constructor for 'M1' must explicitly initialize the reference member 'r}}
};
struct M2 {
  const int c;
  M2() {} // expected-error {{constructor for 'M2' must explicitly initialize the const member 'c}}
};
struct M3 {
  P p;
};
struct M4 {
  int x;
};
struct M5 : A {
  M5() : A(), A() {} // expected-error {{multiple initializations given for base 'A}}
  M5(int) : P(1) {} // expected-error {{type 'P' is not a direct or virtual base of 'M5}}
  M5(char) : M5(1), A() {} // expected-error {{an initializer for a delegating constructor must appear alone}}
};
struct M6 {
  int &r = 3; // expected-error {{non-const lvalue reference to type 'int' cannot bind to a temporary of type 'int}}
  const int &cr;
};
struct M7 {
};
struct D1 {
  D1() : D1() {} // expected-error {{constructor for 'D1' creates a delegation cycle}}
};
void f() {
  A a1 = {1, 2, 3}; // expected-error {{excess elements in struct initializer}}
  A a4 = {.z = 1}; // expected-error {{field designator 'z' does not refer to a}}
  A a5(1, 2, 3); // expected-error {{excess elements in struct initializer}}
  A a6 = 1; // expected-error {{no viable conversion from 'int' to 'A}}
  new V; // expected-error {{allocating an object of abstract class type 'V}}
  V *pv = new V[2]; // expected-error {{allocating an object of abstract class type 'V}}
  P p2 = {1, 2}; // expected-error {{no matching constructor for initialization of 'P}}
  p3.p = 1; // expected-error {{use of undeclared identifier 'p3}}
  p3.q = 2; // expected-error {{use of undeclared identifier 'p3}}
  R r; // expected-error {{call to implicitly-deleted default constructor of 'R}}
  R r2 = {}; // expected-error {{reference member of type 'int &' uninitialized}}
  R r3{1, 2}; // expected-error {{non-const lvalue reference to type 'int' cannot bind to a temporary of type 'int}}
  E1 e = 1; // expected-error {{no viable conversion from 'int' to 'E1}}
  E1 e2 = {1, 2}; // expected-error {{chosen constructor is explicit in copy-initialization}}
  E1 e3(1);
  E1 e4 = {1}; // expected-error {{chosen constructor is explicit in copy-initialization}}
  take({1}); // expected-error {{no matching function for call to 'take'}}
  Agg g = {1, 2, 3, 4, 5}; // expected-error {{excess elements in struct initializer}}
  Agg g2 = {{1, 2}, {3, 4, 5}}; // expected-error {{excess elements in array initializer}}
  int x = {};
  int y{};
  int z{1, 2}; // expected-error {{excess elements in scalar initializer}}
  int *q = {1}; // expected-error {{cannot initialize a variable of type 'int *' with an rvalue of type 'int}}
  int w(1, 2); // expected-error {{excess elements in scalar initializer}}
  int arr2[2]{1, 2, 3}; // expected-error {{excess elements in array initializer}}
  int arr3[2](1, 2, 3); // expected-error {{excess elements in array initializer}}
  char s2[3] = {'a', 'b', 'c', 'd'}; // expected-error {{excess elements in array initializer}}
  int arr4[2] = arr2; // expected-error {{array initializer must be an initializer list}}
  int arr5[] = arr2; // expected-error {{array initializer must be an initializer list}}
  const int &cr = {1};
  int &rr = {1}; // expected-error {{non-const lvalue reference to type 'int' cannot bind to a}}
  int &&rv = {1};
  const int &cr2 = {1, 2}; // expected-error {{excess elements in scalar initializer}}
  A &ra = {1, 2}; // expected-error {{non-const lvalue reference to type 'A' cannot bind to an initializer list temporary}}
  bool b = {1};
  char c = {300}; // expected-error {{constant expression evaluates to}}
  unsigned u = {-1}; // expected-error {{constant expression evaluates to}}
  float fl = {1.0};
  float fl2 = {1e50}; // expected-error {{constant expression evaluates to}}
  long l = {1ul};
  int en = {x};
  char cx = {x}; // expected-error {{non-constant-expression cannot be narrowed from type 'int' to 'char' in initializer list}}
  short sh{x}; // expected-error {{non-constant-expression cannot be narrowed from type 'int' to 'short' in initializer list}}
  enum class K { a };
  K k = 1; // expected-error {{cannot initialize a variable of type}}
  K k2{1};
  K k3 = {1}; // expected-error {{cannot initialize a variable of type}}
  K k4 = K(1);
  enum U { ua };
  U u1{1}; // expected-error {{cannot initialize a variable of type}}
  U u2 = 1; // expected-error {{cannot initialize a variable of type}}
  bool bn = nullptr; // expected-error {{cannot initialize a variable of type 'bool' with an rvalue of type 'std::nullptr_t}}
  bool bn2(nullptr);
  int in = nullptr; // expected-error {{cannot initialize a variable of type 'int' with an rvalue of type 'std::nullptr_t}}
  int *pn = 0;
  int *pn2 = 1; // expected-error {{cannot initialize a variable of type 'int *' with an rvalue of type 'int}}
  int *pn3 = false; // expected-error {{cannot initialize a variable of type 'int *' with an rvalue of type 'bool}}
  void *vp = &x;
  int *ip = vp; // expected-error {{cannot initialize a variable of type 'int *' with an lvalue of type 'void *}}
  auto [m, n] = a1;
  auto [i1] = x; // expected-error {{cannot bind non-class, non-array type 'int}}
  A *pa = new A{1, 2, 3}; // expected-error {{excess elements in struct initializer}}
  int *pi = new int[2]{1, 2, 3}; // expected-error {{excess elements in array initializer}}
  new int[x][x]; // expected-error {{array size is not a constant expression}}
  new auto; // expected-error {{new expression for type 'auto' requires a constructor argument}}
  new A(1.5);
  new void; // expected-error {{allocation of incomplete type 'void}}
  new int &; // expected-error {{cannot allocate reference type 'int &' with new}}
  new (3) int; // expected-error {{no matching function for call to 'operator new}}
  unsigned char uc[2] = "a";
  wchar_t wc[] = "a"; // expected-error {{initializing wide char array with non-wide string literal}}
  char ch[] = L"a"; // expected-error {{initializing char array with wide string literal}}
  char16_t c16[] = u8"a"; // expected-error {{initializing wide char array with non-wide string literal}}
  const char *cc = u"a"; // expected-error {{cannot initialize a variable of type 'const char *' with an lvalue of type 'const char16_t[2]}}
  char8_t c8[] = "a"; // expected-error {{initializing 'char8_t' array with plain string literal}}
}
// A copy of one of these needs another copy first.
struct ViaCopy;
struct NotConst {
  NotConst(ViaCopy const &);
  NotConst(NotConst &);
};
struct ViaCopy {
  ViaCopy(NotConst);
};
NotConst copy(NotConst const &from) {
  return from; // expected-error {{no matching constructor for initialization of 'NotConst'}}
}
// Constructors that only give some members a value do not make a const object possible. Anonymous unions need none.
struct Half {
  int a = 1, b;
};
struct Whole {
  int a = 1, b = 2;
};
struct HalfInUnion {
  union {
    struct {
      int a = 1, b;
    };
  };
};
struct Mutable {
  int a = 1;
  mutable int b;
};
static const union { int unnamed; };
void constObjects() {
  const Whole whole;
  const Mutable with_mutable;
  static const union { int c; };
  const union { int d; };
  const Half half; // expected-error {{default initialization of an object of const type 'const Half' without a user-provided default constructor}}
}
const HalfInUnion in_union; // expected-error {{default initialization of an object of const type 'const HalfInUnion' without a user-provided default constructor}}
namespace variable_arrays { struct S { S(); }; void f(int n) { S a[n] = {}; S b[n]{}; int c[n] = {}; } } // expected-error 3 {{variable-sized object may not be initialized}}

namespace members_without_elements {
struct Empty {};
struct A { Empty e; int i; };
struct B : Empty { int i; };
union U { Empty e; float f; };
Empty e;
A a = {{}, 1}, b = {e, 1}, c = {Empty(), 1};
A d = {1, 2}; // expected-error {{initializer for aggregate with no elements requires explicit braces}}
B f = {1}; // expected-error {{initializer for aggregate with no elements requires explicit braces}}
U u = {0}; // expected-error {{initializer for aggregate with no elements requires explicit braces}}
} // namespace members_without_elements
namespace two_members_of_a_union {
struct N {
  N();
  ~N();
};
union U {
  ~U();
  N x;
  float y;
  struct {
    int a, b;
  } z;
};
struct S {
  union {
    int a;
    float b;
  };
  int c;
};
U u1{.x = N{}}, u2[] = {{.y = 1}, {.z = {.a = 1, .b = 2}}};
U u3{.x = N{}, .y = 1}; // expected-error {{initializer would partially override prior initialization of object of type}}
S s1{.a = 1, .c = 2};
S s2{.a = 1, .b = 2}; // expected-error {{initializer partially overrides prior initialization of this subobject}}
void f(S);
int f(struct T);
struct T {
  int a, b;
};
int i = f({.a = 1, .b = 2});
} // namespace two_members_of_a_union
namespace bitfield_narrowing {
struct BF {
  int s3 : 3;
  int s8 : 8;
  unsigned u1 : 1;
  unsigned u2 : 2;
  unsigned u7 : 7;
  unsigned u8 : 8;
};
void check(BF bf) {
  unsigned long a1{bf.s3}; // expected-error {{non-constant-expression cannot be narrowed from type 'int' to 'unsigned long' in initializer list}}
  unsigned short a2{bf.s3}; // expected-error {{non-constant-expression cannot be narrowed from type 'int' to 'unsigned short' in initializer list}}
  bool a3{bf.u1};
  bool a4{bf.u2}; // expected-error {{non-constant-expression cannot be narrowed from type 'unsigned int' to 'bool' in initializer list}}
  bool a5{bf.s3}; // expected-error {{non-constant-expression cannot be narrowed from type 'int' to 'bool' in initializer list}}
  unsigned char a6{bf.u8};
  signed char a7{bf.u8}; // expected-error {{non-constant-expression cannot be narrowed from type 'unsigned int' to 'signed char' in initializer list}}
  signed char a8{bf.u7};
  signed char a9{bf.s8};
}
// An assignment, pre-increment or comma that gives the bit-field has its width; a conditional or a vector element not.
using V = __attribute__((vector_size(16))) int;
void results(BF bf, int x, V v) {
  bool b1{bf.u1 = 5}, b2{bf.u1 += 1}, b3{++bf.u1}, b4{(x, bf.u1)}, b5{(bf.u1 = 1) = 0}, b6{++(x, bf.u1)};
  bool b7{bf.u1++}; // expected-error {{non-constant-expression cannot be narrowed from type 'unsigned int' to 'bool'}}
  bool b8{x ? bf.u1 : bf.u1}; // expected-error {{non-constant-expression cannot be narrowed from type 'unsigned int' to 'bool'}}
  bool b9{v[0]}; // expected-error {{non-constant-expression cannot be narrowed from type 'int' to 'bool'}}
}
} // namespace bitfield_narrowing

// A cast to T of a value of the type const T has the type T.
namespace casts_of_const_values {
struct S {
  S(int);
  S(const S &);
  S(S &&);
  ~S();
  void change();
};
const S constant();
const S &reference();
int take(S &&);
char take(const S &&);
void f(bool b) {
  S &&direct = S(constant());
  S &&list = S{constant()};
  S &&cast = static_cast<S>(b ? S(3) : reference());
  S(constant()).change();
  static_assert(__is_same(decltype((S)constant()), S), "");
  static_assert(sizeof(take(S(constant()))) == sizeof(int), "");
  static_assert(sizeof(take(constant())) == 1, "");
  static_assert(__is_same(decltype(b ? S(3) : reference()), const S), "");
  S &&none = constant(); // expected-error {{S' to }}
}
}
struct Variadic { Variadic(int, ...); };
Variadic designated = {.x = 1}; // expected-error {{initialization of non-aggregate type 'Variadic' with a designated initializer list}}
int number = {.x = 1}; // expected-error {{initialization of non-aggregate type 'int' with a designated initializer list}}
struct Converted { operator int() const; };
struct OneInt { int n; };
template <class T> concept FromDesignated = requires { T({.x = Converted()}); };
static_assert(!FromDesignated<OneInt>);
struct Self { double x; int y; };
void takeSelf(const Self &);
void notSelf(Self s) { takeSelf({.y = s}); } // expected-error {{no matching function for call to 'takeSelf'}}
// Elements without a value are initialized from {}, for which an explicit constructor cannot be used.
struct ExplicitDefault { explicit ExplicitDefault(); };
struct WithElements { int n; ExplicitDefault e[2]; };
WithElements omitted = {1}; // expected-error {{chosen constructor is explicit in copy-initialization}}
template <class T> auto listed(int) -> decltype(T{1}, 1);
template <class T> char listed(...);
static_assert(sizeof(listed<WithElements>(0)) == 1);
ExplicitDefault without_list[2];

// Elements without an initializer are initialized from {} in braces and value-initialized in parentheses.
namespace rest_of_aggregates {
struct Explicit {
  explicit Explicit();
};
struct Inner {
  int i;
  Explicit e;
};
struct Array {
  Inner a[2];
};
struct Outer {
  int i;
  Inner inner;
};
template <class T> concept FromBraces = requires { T{}; };
template <class T> concept FromParentheses = requires { T(1); };
static_assert(!FromBraces<Inner> && !FromBraces<Array> && !FromBraces<Outer>);
static_assert(FromParentheses<Inner> && FromParentheses<Outer>);
Array array{}; // expected-error {{chosen constructor is explicit in copy-initialization}}
Outer outer(1);
} // namespace rest_of_aggregates

// A defaulted default constructor is deleted if the one of a member or base is ambiguous.
namespace ambiguous_default_constructors {
struct Ambiguous {
  Ambiguous(int = 0);
  Ambiguous(long = 0);
};
struct Templates {
  template <class T = int> Templates(T * = nullptr);
  template <class T = int> Templates(T ** = nullptr);
};
struct Better {
  Better(int = 0);
  template <class T = int> Better(T = 0);
};
template <class T> struct Member {
  T t;
};
template <class T> struct Base : T {};
template <class T> concept DefaultInitializable = requires { T(); };
static_assert(!DefaultInitializable<Member<Ambiguous>> && !DefaultInitializable<Base<Ambiguous>>);
static_assert(!DefaultInitializable<Member<Templates>>);
static_assert(DefaultInitializable<Member<Better>>);
} // namespace ambiguous_default_constructors

// An unevaluated temporary needs a destructor, except the operand of decltype.
namespace unevaluated_temporaries {
struct S {
  int i;
  ~S() = delete;
};
template <class T> struct Type;
template <class T> T make();
template <class T> int byReference(const T &);
template <class T> int byValue(T);
template <class T> concept Call = requires { make<T>(); };
template <class T> concept List = requires { byReference<T>({1}); };
template <class T> concept Copy = requires { byValue<T>({1}); };
template <class T> concept Cast = requires { static_cast<T>(1); };
template <class T> concept Decltype = requires { typename Type<decltype(make<T>())>; };
static_assert(!Call<S> && !List<S> && !Copy<S> && !Cast<S> && Decltype<S>);
} // namespace unevaluated_temporaries

// A braced list in a list can choose a constructor without parameters, though it cannot be passed to "...".
namespace variadic_constructors {
struct Variadic {
  Variadic(...);
};
struct Better {
  Better(...);
  Better(int = 0);
};
template <class T> concept FromNestedBraces = requires { T{{}}; };
static_assert(!FromNestedBraces<Variadic> && FromNestedBraces<Better>);
Better better{{}}, copied = {{}};
} // namespace variadic_constructors

// A deleted destructor of a part deletes the implicit default constructor, also for a part with an initializer.
namespace parts_without_destructor {
struct D {
  ~D() = delete;
};
template <class T> concept DefaultInitialized = requires { new T; };
struct Initialized {
  D d = {};
};
union Variant {
  int i;
  D d;
};
union InitializedVariant {
  int i = 1;
  D d;
};
static_assert(DefaultInitialized<D> && !DefaultInitialized<Initialized>);
static_assert(!DefaultInitialized<Variant> && DefaultInitialized<InitializedVariant>);

// Aggregate initialization potentially invokes the destructor of each element.
template <class T, class... Args> concept ListInitialized = requires(Args... args) { new T{args...}; };
struct Holder {
  int i;
  D d;
};
struct Derived : D {};
struct Outer {
  Holder h;
};
static_assert(ListInitialized<D> && !ListInitialized<Holder> && !ListInitialized<Holder, int>);
static_assert(!ListInitialized<Derived> && !ListInitialized<Outer> && !ListInitialized<Variant, int>);
Holder *holder = new Holder{1}; // expected-error {{attempt to use a deleted function}}
// Overload resolution does not look at the destructors, so the call is ambiguous.
struct Number {
  int i;
};
void take(Holder);
void take(Number);
template <class T> concept Takes = requires(T i) { take({i}); };
static_assert(!Takes<int>);
} // namespace parts_without_destructor

// The conversion of a function or a pointer to member to bool is narrowing, as is that of a pointer.
namespace functions_to_bool {
int function(int);
template <class T> void functionTemplate(T);
struct Member {
  void f();
};
template <class T> struct TwoValues {
  TwoValues(T, T);
};
template <auto F> concept Fits = requires { bool{F}; };
template <class T> concept NamesFit = requires { T{function}; } || requires { T{&functionTemplate<int>}; };
static_assert(!Fits<&function> && !Fits<&Member::f> && !NamesFit<bool> && NamesFit<int (*)(int)>);
bool from_function{&function}; // expected-error {{type 'int (*)(int)' cannot be narrowed to 'bool' in initializer list}}
TwoValues<const bool> argument{true, &function}; // expected-error {{type 'int (*)(int)' cannot be narrowed to 'bool' in initializer list}}
bool converted(&function), copied = function;
} // namespace functions_to_bool

// Overload resolution does not take what is only an extension: braces left out behind a designator, a part that is
// initialized twice, and two members of a union.
namespace ranking_designators {
struct Int {
  int a, b;
};
union Union {
  int a, b;
};
struct Nested {
  Int a;
  int b;
};
struct Outer {
  Nested n;
};
struct Derived : Int {
  Int a;
};
int &choose(Int);
char &choose(Union);
long &choose(Nested);
template <class T, class U> constexpr bool is_same = false;
template <class T> constexpr bool is_same<T, T> = true;
static_assert(is_same<decltype(choose({.a = 1, .b = 2})), int &>);
static_assert(is_same<decltype(choose({.a = {1, 2}, .b = 2})), long &>);
void takeNested(Nested); // expected-note 2 {{candidate function not viable}}
void takeOuter(Outer);   // expected-note {{candidate function not viable}}
void takeInt(Int);       // expected-note {{candidate function not viable}}
void test() {
  takeNested({.a = {1}});
  takeNested({.a = 1});         // expected-error {{no matching function for call to 'takeNested'}}
  takeNested({.a = 1, .b = 2}); // expected-error {{no matching function for call to 'takeNested'}}
  takeOuter({.n = {.a = 1}});
  takeOuter({.n.a.b = 1});
  takeOuter({.n.a = 1});        // expected-error {{no matching function for call to 'takeOuter'}}
  takeInt({.a = 1, .a = 2});    // expected-error {{no matching function for call to 'takeInt'}}
  Nested nested{.a = 1};
}
// The list is no Derived, so it initializes the base.
static_assert(Derived({.a = 5}).Int::a == 5);
} // namespace ranking_designators

// Narrowing in a nested list does not make a candidate not viable.
namespace narrowing_in_nested_lists {
struct Char { char m; };
struct Long { long m; };
struct FromChar { FromChar(char); };
struct Member { FromChar m; };
int one(Char); // expected-note 0+{{}}
int ellipsis(Char); // expected-note 0+{{}}
int ellipsis(...); // expected-note 0+{{}}
int two(Char); // expected-note 0+{{}}
int two(Long); // expected-note 0+{{}}
int constructor(Member); // expected-note 0+{{}}
int constructor(Long); // expected-note 0+{{}}
int fits = one({{100}});
int narrows = one({{1000}}); // expected-error {{cannot be narrowed to type 'char'}} expected-note 0+{{}}
int chosen = ellipsis({{1000}}); // expected-error {{cannot be narrowed to type 'char'}} expected-note 0+{{}}
int ambiguous = two({{1000}}); // expected-error {{call to 'two' is ambiguous}}
int by_constructor = constructor({{1000}}); // expected-error {{call to 'constructor' is ambiguous}}
template <class T> concept Callable = requires(T t) { one({{t}}); };
static_assert(Callable<char> && !Callable<int>);
// The default member initializer is not used except for the ranking.
struct Bool { bool m; };
struct Default {
  long l;
  Bool b{l}; // expected-error {{cannot be narrowed from type 'long' to 'bool'}} expected-note 0+{{}}
};
int unused(Default);
int unused(const int *);
int size = sizeof(unused({}));
} // namespace narrowing_in_nested_lists

// Unnamed bit-fields are not members ([class.bit]/2).
namespace unnamed_bit_fields {
struct E {};
struct Nested { char : 1; E e; int n; };
struct BaseAtBeginning : E { Nested m; };
static_assert(!__is_standard_layout(BaseAtBeginning));
struct Anonymous : E { union { int n; struct { char : 0; E e; }; }; };
static_assert(!__is_standard_layout(Anonymous));
struct Private { int n; private: int : 3; };
constexpr Private object{1};
static_assert(__is_standard_layout(Private) && __is_aggregate(Private) && __is_pod(Private));
template <Private p> constexpr int value = p.n;
static_assert(value<object> == 1);
class AllPrivate { int : 3; int n; };
static_assert(__is_standard_layout(AllPrivate) && !__is_aggregate(AllPrivate));
struct Mixed { int n; private: int m : 3; };
static_assert(!__is_standard_layout(Mixed) && !__is_aggregate(Mixed));
// The class is a POD for the purpose of layout, so its tail padding is not reused. g++ reuses it.
struct Padded { int n; char c; private: int : 3; };
struct Derived : Padded { char t; };
static_assert(sizeof(Padded) == 8 && sizeof(Derived) == 12 && __builtin_offsetof(Derived, t) == 8);
struct PaddedMixed { int n; char c; private: int m : 3; };
struct DerivedMixed : PaddedMixed { char t; };
static_assert(sizeof(PaddedMixed) == 8 && sizeof(DerivedMixed) == 8 && __builtin_offsetof(DerivedMixed, t) == 6);
} // namespace unnamed_bit_fields

// [dcl.init.ref]: a reference to an object that is restrict has to be one to a restrict type.
namespace restrict_references {
int *p;
int *__restrict rp;
int *__restrict &a = p;
int *const &b = rp; // expected-error {{'int *const'}}
int *&&c = rp;      // expected-error {{'int *'}}
int *const &d = static_cast<int *>(rp);
void take(int *&);
int take(...);
int e = take(rp);
template <class T> int deduce(T *const &);
template <class T> char *deduce(T &);
char *f = deduce(rp);
struct ToRestrict {
  operator int *__restrict &();
} g;
int *h = ++g, *i = g += 1;
} // namespace restrict_references

// [dcl.init.general]/16: a list in parentheses initializes objects of classes, not scalars or references.
namespace lists_in_parentheses {
struct A {
  int x;
};
struct S {
  int i;
  A a;
  S() : i({1}), a({1}) {} // expected-error {{cannot initialize non-class type 'int' with a parenthesized initializer list}}
};
int i({0});        // expected-error {{cannot initialize non-class type 'int' with a parenthesized initializer list}}
int *p = new int({0}); // expected-error {{cannot initialize non-class type 'int' with a parenthesized initializer list}}
const A &r({1});   // expected-error {{' with a parenthesized initializer list}}
A a({1});
const A &b{1};
int j{0}, k = int{};
template <class T> concept FromList = requires { T({}); };
static_assert(FromList<A> && !FromList<int> && !FromList<const int &>);
} // namespace lists_in_parentheses

// A conditional with a constant condition is neither the literal 0 nor a string literal, but as constant as its operand.
namespace constant_conditions {
int *p = true ? 0 : 1; // expected-error {{cannot initialize a variable of type 'int *' with an rvalue of type 'int'}}
char text[] = true ? "ab" : "cd"; // expected-error {{initializer}}
int *q = false ? 0 : nullptr;
constexpr char f(int *) { return 'p'; }
constexpr int f(long) { return 'l'; }
static_assert(f(true ? 0 : 1) == 'l' && sizeof(f(sizeof(int) == 4 ? 0 : 1)) == sizeof(int));
constexpr const char *s = true ? "ab" : "cd";
static_assert(s[1] == 'b' && __builtin_strlen(false ? "ab" : "cde") == 3 && sizeof(true ? "ab" : "cd") == 3);
static_assert(__builtin_constant_p(__builtin_strlen(true ? "ab" : "cd")));
} // namespace constant_conditions

// [dcl.init.list]/3.8: a list makes an enumeration from a value that converts to its type implicitly.
namespace lists_for_enumerations {
enum Fixed : short { f };
enum class Scoped { s };
enum class Other { o };
Fixed a{Scoped::s}; // expected-error {{cannot initialize}}
Scoped b{Other::o}; // expected-error {{cannot initialize}}
Scoped c{f}, d{1}, e{Scoped::s};
Fixed g = Fixed(Scoped::s);
} // namespace lists_for_enumerations

// [expr.type.conv]/2: void{} has no operand.
template <class... T> void void_list(T... t) { void{t...}; } // expected-error {{initializer type 'void'}}
template void void_list<>();
template void void_list(int); // expected-note {{requested here}}

// T({}) makes no copy, but the constructor that it chooses must not be deleted.
struct NoCopy {
  NoCopy() = default;
  NoCopy(const NoCopy &) = delete; // expected-note 0+ {{}}
};
struct HasNoCopy {
  NoCopy member;
  HasNoCopy() : member({}) {} // expected-error {{call to deleted constructor of 'NoCopy'}}
};
NoCopy no_copy({}); // expected-error {{call to deleted constructor of 'NoCopy'}}
struct FromInt { FromInt(int = 0); FromInt(const FromInt &) = delete; } from_int({});

// The elements behind a designator are not counted one by one.
namespace long_arrays {
struct A { int a[2000000000]; };
int size(const A &);
int n = size({.a[4] = 1, 2});
} // namespace long_arrays

// Designators with several indices are no lambdas.
namespace array_designators {
constexpr int matrix[2][2] = {[1][0] = 3, 4};
static_assert(matrix[0][0] == 0 && matrix[1][0] == 3 && matrix[1][1] == 4);
constexpr int cube[2][2][2] = {[0] = {{1}}, [1][0][1] = 5};
static_assert(cube[0][0][0] == 1 && cube[1][0][1] == 5);
struct Callback { int (*call)(int); } callbacks[] = {[] [[noreturn]] (int) -> int { throw 1; }, {[](int x) { return x; }}};
} // namespace array_designators

// [over.ics.rank]/3.1: fewer elements are better in arrays of the same element type, which int and const int are not.
namespace array_parameters {
char fewer(int (&&)[3]);
char (&fewer(int (&&)[1]))[2];
static_assert(sizeof(fewer({1})) == 2);
char no_template(int (&&)[3]);
template <class T, unsigned long N> char (&no_template(const T (&)[N]))[2];
static_assert(sizeof(no_template({1})) == 1 && sizeof(no_template({1, 2, 3, 4})) == 2);
// clang ignores the const and takes the second function of each pair.
#ifdef __lamvil__
char rvalue(int (&&)[3]);
char (&rvalue(const int (&)[1]))[2];
static_assert(sizeof(rvalue({1})) == 1);
int neither(int (&&)[3]);
int neither(const int (&&)[1]);
int i = neither({1}); // expected-error {{ambiguous}}
#endif
} // namespace array_parameters
