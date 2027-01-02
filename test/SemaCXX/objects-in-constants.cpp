// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: not lamvil -fno-clang -std=c++20 -DLAMVIL_ONLY -ferror-limit=0 -c %s -o /dev/null 2>&1 | FileCheck %s
// What constant expressions may do with objects and addresses.
struct Part { int u; constexpr Part(int) {} }; // expected-note 0+{{}}
struct Whole { Part s; constexpr Whole() : s(1) {} };
struct Elements { int u[3]; constexpr Elements(int) { u[0] = 1; } }; // expected-note 0+{{}}
constexpr Part part(1); // expected-error {{must be initialized by a constant expression}}
constexpr Whole whole; // expected-error {{must be initialized by a constant expression}}
constexpr Part parts[2] = {1, 2}; // expected-error {{must be initialized by a constant expression}}
constexpr Elements elements(1); // expected-error {{must be initialized by a constant expression}}
constexpr int local() { Part s(1); return 1; } static_assert(local());

constexpr unsigned other(const int *p) { return *reinterpret_cast<const unsigned *>(p); } // expected-error 0+{{never produces}}
constexpr int four = 4;
constexpr unsigned from_other = other(&four); // expected-error {{must be initialized by a constant expression}}
constexpr void *number = (void *)1LL; // expected-error {{must be initialized by a constant expression}}
constexpr int *zero = reinterpret_cast<int *>(0); // expected-error {{must be initialized by a constant expression}}
constexpr double d = 1.0;
constexpr unsigned char byte = (unsigned char &)d; // expected-error {{must be initialized by a constant expression}}
constexpr const int *same = (const int *)&four, *null = (int *)0, *through = (const int *)(int *)&four;
int variable;
unsigned &reference = (unsigned &)variable;
unsigned *const pointer = (unsigned *)&variable;

struct A { int a; };
struct B : A { int b; };
struct C : A {};
struct Holder { int first; B b[2]; };
constexpr A a{};
constexpr const B &no_b = static_cast<const B &>(a); // expected-error {{must be initialized by a constant expression}}
constexpr bool down(bool is_b) { B b{}; C c{}; A *p = is_b ? static_cast<A *>(&b) : &c; return static_cast<B *>(p) == &b; }
constexpr bool no_down = down(false); // expected-error {{must be initialized by a constant expression}}
constexpr Holder holder{};
constexpr const A &in_holder = holder.b[1];
static_assert(down(true) && &static_cast<const B &>(in_holder) == &holder.b[1]);

struct Mutable { mutable int m = 0; int n = 1; };
struct HasMutable { Mutable a; };
constexpr HasMutable mutables;
constexpr int m = mutables.a.m; // expected-error {{must be initialized by a constant expression}}
constexpr Mutable copy = mutables.a; // expected-error {{must be initialized by a constant expression}}
static_assert(mutables.a.n && Mutable().m == 0);
constexpr int in_function() { Mutable x; x.m = 3; Mutable y = x; return y.m; } static_assert(in_function() == 3);

struct Changes { const A a; constexpr Changes() : a{1} { const_cast<A &>(a).a = 3; } }; // expected-error 0+{{never produces}}
constexpr Changes changes; // expected-error {{must be initialized by a constant expression}}

union Bytes { float f; unsigned char c[4]; };
constexpr Bytes bytes = {1.0};
constexpr unsigned char c0 = bytes.c[0]; // expected-error {{must be initialized by a constant expression}}
constexpr int change() { Bytes u = {1.0}; u.c[0] = 2; return u.c[0]; } static_assert(change() == 2);
union Nested { struct { int a, b; } s; int i[2]; long l; };
constexpr Nested nested = {{1, 2}};
static_assert(nested.s.b == 2);

struct Pointers { int *d[2]; };
struct Chars { char d[16]; };
struct Unions { union { int a; float b; } u; };
constexpr Chars chars = __builtin_bit_cast(Chars, Pointers{}); // expected-error {{must be initialized by a constant expression}}
constexpr Pointers pointers = __builtin_bit_cast(Pointers, Chars{}); // expected-error {{must be initialized by a constant expression}}
constexpr int in_union = __builtin_bit_cast(int, Unions{}); // expected-error {{must be initialized by a constant expression}}
static_assert(__builtin_bit_cast(A, 1.0f).a == 0x3f800000);

int g[3];
extern int unknown[];
struct Flexible { int n; int d[]; };
extern Flexible flexible;
constexpr int *end = g + 3, *first = unknown;
constexpr int *beyond = g + 4; // expected-error {{must be initialized by a constant expression}}
constexpr int *before = g - 1; // expected-error {{must be initialized by a constant expression}}
constexpr int *behind = &variable + 2; // expected-error {{must be initialized by a constant expression}}
int *const allowed = g + 4, *any = unknown + 9, *flex = flexible.d + 4;

constexpr volatile int v = 1;
constexpr int of_volatile = v; // expected-error {{must be initialized by a constant expression}}
int at_run_time = v;

struct Base { int i = 1; constexpr ~Base() {} };
struct Derived : Base {};
struct VirtualBase { constexpr virtual ~VirtualBase() {} };
struct VirtualDerived : VirtualBase {};
constexpr bool deletes(bool is_derived) { Base *p = is_derived ? new Derived : new Base; delete p; return true; }
static_assert(deletes(false));
static_assert(deletes(true)); // expected-error {{not an integral constant expression}}
constexpr bool deletesVirtual() { VirtualBase *p = new VirtualDerived; delete p; return true; } static_assert(deletesVirtual());
namespace std { struct nothrow_t {}; extern const nothrow_t nothrow; } void *operator new(decltype(sizeof 0), const std::nothrow_t &) noexcept;
constexpr int newNothrow(int i) { int *p = new (std::nothrow) int(i); int value = p ? *p : -1; delete p; return value; } static_assert(newNothrow(3) == 3);
// A jump past a variable without an initializer.
constexpr int jump(int n) { switch (n) { int z; case 1: z = 3; return z; default: return 2; } } static_assert(jump(1) == 3 && jump(0) == 2);
constexpr int nestedUnions() { union { union { int x{0}; char y; }; long z; }; y = 1; z = 2; return z; } static_assert(nestedUnions() == 2);

template <const int *p> struct PointerArg {};
template <const int &r> struct ReferenceArg {};
struct Lasting { static constexpr const int &r = 43; };
PointerArg<&Lasting::r> to_temporary; // expected-error {{template argument}}
ReferenceArg<Lasting::r> of_temporary; // expected-error {{template argument}}
template <A a> struct ObjectArg { PointerArg<&a.a> *p; ReferenceArg<a.a> *r; };
template <A a> constexpr const A *address() { return &a; }
static_assert(address<A{1}>() == address<A{1}>());

constexpr void *any_object = &variable;
constexpr int *from_void = static_cast<int *>(any_object); // expected-error {{must be initialized by a constant expression}}
constexpr const void *still_void = static_cast<const void *>(any_object);
int *const folded = (int *)any_object;
constexpr int A::*other_member = reinterpret_cast<int(A::*)>(&B::b); // expected-error {{must be initialized by a constant expression}}

struct NoValue : A { constexpr NoValue(int i) : A{i} {} int n; };
constinit NoValue no_value(0); // expected-error {{variable does not have a constant initializer}}
struct AllKinds : Base { A a[2]; int : 5; int bits : 3; union { char c; long l; }; _Complex float z; float __attribute__((ext_vector_type(3))) v; int A::*p; const A &r; long double d; char end; };
constexpr AllKinds all_kinds{{}, {}, 1, {'c'}, {}, {}, &A::a, a, 1, 'e'};

consteval int one() { return 1; }
static_assert(one() == 1 && 1 << 31 < 0 && -1 << 1 == -2);

namespace past_the_end_and_null {
struct E {};
struct D : E { int n; int m; constexpr int f() const { return 1; } };
D arr[3][3];
D d{};
constexpr D *nd = nullptr;
constexpr E *ne = nullptr;
static_assert((E *)nd == 0 && (D *)ne == 0);
constexpr const int *np0 = (int *)nullptr + 0;
constexpr const int &nf = nd->n; // expected-error {{must be initialized by a constant expression}}
constexpr const int &mf = nd->m; // expected-error {{must be initialized by a constant expression}}
constexpr const int *np1 = &(*(int(*)[4])nullptr)[0]; // expected-error {{must be initialized by a constant expression}}
constexpr const int *np2 = &(*(int(*)[4])nullptr)[2]; // expected-error {{must be initialized by a constant expression}}
constexpr E *pe = &d + 1; // expected-error {{must be initialized by a constant expression}}
constexpr const int *pn = &(&d + 1)->n; // expected-error {{must be initialized by a constant expression}}
constexpr D *parr = &arr[3][0]; // expected-error {{must be initialized by a constant expression}}
constexpr D *parr_ok = &arr[2][3];
struct Zero { int n; int a[0]; } zero;
constexpr int *zero_ok = zero.a;
constexpr int k_ok = d.f();
constexpr int k_bad = (&d)[1].f(); // expected-error {{must be initialized by a constant expression}}
constexpr const int &deref_past(const int *q) { return q[0]; }
constexpr int deref_past_ok = (deref_past(&d.m + 1), 0);
} // namespace past_the_end_and_null

namespace nested_union_active {
struct A {
  int n;
  union {
    char c;
    double d = 4.0;
  };
};
constexpr A a1 { 1, { 3 } };
constexpr A a2 { 1 };
static_assert(a1.c == 3);
static_assert(a2.d == 4.0);
static_assert(a1.d == 4.0); // expected-error {{static assertion expression is not an integral constant expression}}
constexpr double bad = a1.d; // expected-error {{must be initialized by a constant expression}}
struct B {
  union U {
    char c;
    double d;
  } u;
};
constexpr B b1 { { 5 } };
static_assert(b1.u.c == 5);
constexpr double bad_b = b1.u.d; // expected-error {{must be initialized by a constant expression}}
} // namespace nested_union_active

// The function of a list that is evaluated adds many nodes to the body of the variable.
namespace std {
template <class E> struct initializer_list { const E *p; decltype(sizeof 0) n; };
}
namespace growing_body {
template <int N> constexpr int sum = N + N + N + N + N + N + N + N + N + N + N + N + N + N + N + N + N + N + N + N;
template <class T> struct Item { int n; constexpr Item(T n) : n(n + sum<1> + sum<2> + sum<3> + sum<4> + sum<5> + sum<6> + sum<7> + sum<8>) {} };
struct List { int n; constexpr List(std::initializer_list<Item<int>> l) : n(l.p[1].n) {} };
constexpr List list = {1, 2};
static_assert(list.n == 722);
} // namespace growing_body

// The interpreter keeps no bytes for a variable that only an address names.
namespace large_objects {
extern char large[3000000000];
struct S {
  char a[3000000000];
  int b;
};
extern S s;
constexpr const char *at(const char *p, long i) { return p + i; }
constexpr const int *after(const int *p, int i) { return p + i; }
static_assert(at(large, 3000000000) - at(large, 1) == 2999999999);
constexpr const char *outside = at(large, 3000000001); // expected-error {{must be initialized by a constant expression}}
constexpr const int *end = after(&s.b, 1);
constexpr const int *behind = after(&s.b, 2); // expected-error {{must be initialized by a constant expression}}
} // namespace large_objects

// [expr.const]/8: the temporary of a reference is a constant if its type is const.
namespace temporaries_of_references {
struct S {
  int a;
};
const S &object = {1};
static_assert(object.a == 1);
constexpr const double &real = 2.5;
static_assert(real == 2.5);
int &&number = 1;
static_assert(number == 1); // expected-error {{not an integral constant expression}}
constexpr S &&fixed = {1};
static_assert(fixed.a == 1); // expected-error {{not an integral constant expression}}
constexpr int inside() {
  int &&r = 3;
  r = 4;
  return r;
}
static_assert(inside() == 4);
} // namespace temporaries_of_references

// The cast of a pointer to an integer is a reinterpret_cast, also for a null pointer.
namespace addresses_as_numbers {
static_assert((long)nullptr == 0); // expected-error {{not an integral constant expression}}
constexpr long zero = reinterpret_cast<long>((int *)0); // expected-error {{must be initialized by a constant expression}}
unsigned long narrowed{(long)nullptr}; // expected-error {{cannot be narrowed}}
template <class T> concept Converted = requires { T{(long)(void *)0}; };
static_assert(Converted<long> && !Converted<int>);
// clang and g++ fold these, as old definitions of offsetof are in such places.
struct Members {
  int a, b[4];
};
enum { folded = (long)nullptr + 2, number = (long)(int *)8, offset = (unsigned long)&((Members *)0)->b[1] };
static_assert(folded == 2 && number == 8 && offset == 8);
struct Padded {
  char padding[(unsigned long)&((Members *)0)->b];
  int field : (long)&reinterpret_cast<const volatile char &>(((Members *)0)->b);
};
static_assert(sizeof(Padded) == 8);
static_assert((long)&((Members *)0)->b == 4); // expected-error {{not an integral constant expression}}
// The comparison folds, but is no constant expression.
const bool is_null = &((Members *)0)->b == nullptr;
char after_folding[is_null + 2];
static_assert(!is_null); // expected-error {{not an integral constant expression}}
} // namespace addresses_as_numbers

// The value of `number` is computed before the instantiation at the end of the file, but it is no constant.
namespace folded_before_instantiation {
const double floating = 7.5;
const int number = (int)floating;
template <class T> void f() {
  static_assert(sizeof(T) && number == 7); // expected-error {{not an integral constant expression}}
}
template void f<int>();
} // namespace folded_before_instantiation

// clang and g++ also fold initializers of other variables in these places.
namespace folded_through_variables {
const float scale = 2;
const int count = scale * 2;
char elements[count];
enum { enumerator = count };
struct S {
  int field : count;
};
static_assert(sizeof elements == 4 && enumerator == 4);
static_assert(count == 4); // expected-error {{not an integral constant expression}}
#ifdef LAMVIL_ONLY
// `asked` is 4, as its initializer is no constant expression. The array must not make it 104. clang takes 4 elements.
constexpr int ask(int i) { return __builtin_is_constant_evaluated() ? i + 100 : i; }
const int asked = ask(count);
// CHECK: :[[#@LINE+1]]:{{.*}} error: variable length array
char asked_elements[asked];
#endif
} // namespace folded_through_variables

// A complex number that is compared with a real one, zeros with signs, and the start of a literal.
static_assert(1.0 == 1.0 + 0.0i && 1.0 != 1.0 + 2.0i && 1 != 1 + 2i && 2i - 2i == 0);
constexpr double sign(double x) { return __builtin_copysign(1, x); }
static_assert(sign(__builtin_fmax(-0.0, 0.0)) == 1 && sign(__builtin_fmax(0.0, -0.0)) == 1);
static_assert(sign(__builtin_fmin(-0.0, 0.0)) == -1 && sign(__builtin_fmin(0.0, -0.0)) == -1);
constexpr bool isKnown(const char *p) { return __builtin_constant_p(p); }
constexpr char array[] = "a";
static_assert(isKnown("a") && !isKnown(&"ab"[1]) && !isKnown(array));

// Objects are gone after an explicit call of the destructor, and only what new gives can be deleted.
namespace ends_of_objects {
struct Number {
  int n = 1;
  constexpr ~Number() {}
};
constexpr int destroyed() {
  Number a;
  a.~Number();
  return a.n;
}
constexpr int d1 = destroyed(); // expected-error {{must be initialized by a constant expression}}
union Storage {
  char c;
  Number a;
  constexpr Storage() : a() {}
  constexpr ~Storage() {}
};
constexpr int destroyed_member(bool is_read) {
  Storage s;
  int n = s.a.n;
  s.a.~Number();
  return is_read ? s.a.n : n;
}
static_assert(destroyed_member(false) == 1);
constexpr int d2 = destroyed_member(true); // expected-error {{must be initialized by a constant expression}}
constexpr int deleteElement(int i) {
  int *p = new int[3]{1, 2, 3};
  delete[] (p + i);
  return 1;
}
static_assert(deleteElement(0) == 1);
constexpr int d3 = deleteElement(1); // expected-error {{must be initialized by a constant expression}}
constexpr int deleteMember() {
  Number *a = new Number;
  delete &a->n;
  return 1;
}
constexpr int d4 = deleteMember(); // expected-error {{must be initialized by a constant expression}}
} // namespace ends_of_objects

// A temporary ends with the initializer, unless the reference extends its lifetime.
namespace temporaries {
constexpr const int &same(const int &i) { return i; }
constexpr int dangling() {
  const int &r = same(1);
  return r;
}
constexpr int t1 = dangling(); // expected-error {{must be initialized by a constant expression}}
struct Reference {
  const int &r;
};
constexpr int extended() {
  const int &r = 1, n = same(2);
  Reference a{3}; // The list extends it.
  const Reference &b = Reference{4};
  return r + n + a.r + b.r;
}
static_assert(extended() == 10);
} // namespace temporaries

// [class.union.general]/5: an assignment to a member begins its lifetime if it is trivially constructible.
namespace members_of_unions {
struct Trivial {
  int a, b;
};
struct Initialized {
  int n = 1;
};
union U {
  int i;
  char c;
  Trivial t;
  Initialized s;
  constexpr U() : i(1) {}
};
constexpr int assignTrivial() {
  U u;
  u.t.a = 2;
  return u.t.a;
}
static_assert(assignTrivial() == 2);
constexpr int assignPart() {
  U u;
  u.s.n = 2;
  return u.s.n;
}
constexpr int u1 = assignPart(); // expected-error {{must be initialized by a constant expression}}
constexpr int assignWhole() {
  U u;
  u.s = Initialized();
  return u.s.n;
}
constexpr int u2 = assignWhole(); // expected-error {{must be initialized by a constant expression}}
union V {
  int i;
  char c;
};
constexpr int first() { return V{}.i; }
static_assert(first() == 0);
union Second {
  int i;
  char c = 3;
};
static_assert(Second{}.c == 3 && Second().c == 3);
constexpr int second(bool is_read) { return is_read ? V{}.c : 0; }
static_assert(second(false) == 0);
constexpr int u3 = second(true); // expected-error {{must be initialized by a constant expression}}
} // namespace members_of_unions

// An implicit copy reads each member. [basic.indet]/2 allows that without a value only for unsigned char and std::byte.
namespace copies {
template <class T> struct Pair {
  T a, b;
};
template <class T> constexpr int construct(bool is_set) {
  Pair<T> p;
  p.a = 1;
  if (is_set)
    p.b = 2;
  Pair<T> q = p;
  return q.a;
}
template <class T> constexpr int assign(bool is_set) {
  Pair<T> p, q;
  p.a = 1;
  if (is_set)
    p.b = 2;
  q = p;
  return q.a;
}
static_assert(construct<int>(true) + assign<int>(true) == 2);
constexpr int c1 = construct<int>(false); // expected-error {{must be initialized by a constant expression}}
constexpr int c2 = assign<int>(false); // expected-error {{must be initialized by a constant expression}}
#ifdef __lamvil__
static_assert(construct<unsigned char>(false) + assign<unsigned char>(false) == 2);
#endif
struct WithUnion {
  int a;
  union {
    int b;
  };
};
constexpr int unionWithoutMember() {
  WithUnion p;
  p.a = 1;
  WithUnion q = p;
  return q.a;
}
static_assert(unionWithoutMember() == 1);
} // namespace copies
