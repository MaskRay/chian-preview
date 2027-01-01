// Objects with static storage: what is computed at run time, when, and their ends.
// RUN: %S/Inputs/compare.sh %s %t
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t.20
extern "C" int printf(const char *, ...);
struct T { const char *name; int i; T(const char *n, int i = 0) : name(n), i(i) { printf("+%s ", n); } T(const T &o) : name(o.name), i(o.i + 1) { printf("copy %s ", name); } ~T() { printf("-%s ", name); } };
int g(int i) { printf("g%d ", i); return i; }
// clang starts inline variables before all others.
inline T shared("shared"); inline int shared_number = g(4); inline const int shared_constant = 6; namespace n { inline T inner("inner"); } struct Inline { static inline T own{"own"}; static inline int counted = g(5); static inline const T &keeps = T("keeps"); };
template <class T> int special = 1; template <class T> struct Special { static int member; template <class U> static int of; }; // Those for given arguments have values of their own.
template <> inline int special<long> = g(14); template <> inline T special<T>{"special"}; template <class U> int special<U *> = 2; template <> inline int special<char *> = g(15); template <> inline int Special<int>::member = g(16); template <> template <> inline int Special<int>::of<int> = g(17);
struct Z { int i = 5; Z() { printf("Z "); } }; struct Y { struct X { static inline Z z; }; static inline Z z, many[2]; static inline int zero; }; // No initializer, but a constructor.
T last __attribute__((init_priority(300))) = T("priority 300"); T before __attribute__((init_priority(200))) = T("priority 200");
T first("first"); template <> int Special<short>::member = g(18); int number = g(1); static int unused = g(2); static const int constant = g(3); T many[3] = {"a", T("b"), "c"}; int known = 5, *pointer = &known; const int &ref = known; int copied = known + number;
const T &kept = T("kept"); static const T &internal = T("internal"); const int &small = 7; const long &converted = known; T &&moved = T("moved"); struct Pair { const T &a, &b; }; const char *text = &"text"[g(0)]; Pair pair = {T("one"), T("two")}; static Pair two[2] = {{first, T("three")}, {T("four"), first}};
struct Plain { int i; ~Plain() { printf("~Plain%d ", i); } }; Plain plain = {4}; static Plain hidden[2] = {{1}, {2}};
namespace n { T outer("outer"); namespace { T unnamed("unnamed"); } }
struct S { static T member; static const int zero = 0; static T array[2]; int f() const { static int calls = g(6); static T local("in method"); return ++calls; } S() { static T made("constructor"); } ~S() { static T gone("destructor"); } };
T S::member("member"); T S::array[2] = {"x", "y"};
int once(int n) { static T local("local", n); static int plain = 3; { static T local("nested"); static int plain = g(n); local.i += plain; } static const T &r = T("temporary").i ? T("other") : T("reference"); static const int &i = g(n); return ++local.i + r.i + i + ++plain; }
static int counter() { static int n; return ++n; } inline int inline_counter() { static int n = 10; static const int *p = &n; return ++n + *p; } namespace { int hidden_counter() { static int n = g(8); return n++; } } extern "C" int c_counter() { static int n = g(9); return n++; }
int attempts; int unsure() { if (++attempts < 3) throw attempts; return attempts; } int retry() { static int v = unsure(); return v; } T failing() { static T t("t", unsure()); return t; }
struct Trivial { int i; Trivial(int i) : i(i) {} }; Trivial trivial(g(11)); static Trivial trivials[2] = {1, 2}; void (*function)() = 0; bool ready = function == nullptr; double half = 1.0 / known; int recursive(int n) { static int depth = 0; ++depth; return n ? recursive(n - 1) : depth; }
struct Order { ~Order() { printf("\norder "); } } order; int through_goto(int n) { int r = 0; again: static int k = g(12); r += k; if (n--) goto again; return r; } static int (*table[])(int) = {once, recursive}; const T *address = &many[1]; int member_value = many[1].i;
// The constructors are constant, but the destructors need code.
struct Q { int i; constexpr Q(int i) : i(i) {} ~Q() { printf("~Q%d ", i); } }; const Q &q = Q(1); static const Q &converted_q = 2; struct R { const Q &q; int i; }; R in_member = {3, 4}; const R &in_both = {5, 6}; int in_function() { static const Q &q = Q(7); static R r{8, 9}; return q.i + r.q.i; }
// The initializer of a variable of a template reads another one, which comes first, also if it is used later.
int identity(int i) { return i; } template <int N> int chain = identity(chain<N - 1> + 1); template <> int chain<0> = 7; template <int N> struct Chain { static int i; }; template <int N> int Chain<N>::i = identity(chain<N> + Chain<N - 1>::i); template <> struct Chain<0> { static inline int i = 100; };
template <int N> const int fixed = identity(N); template <int N> const int known_fixed = N; template <int N> int of_fixed = identity(fixed<N> + known_fixed<N>); int from_chain = chain<5>;
// They run in the order in which the source names the variables, which type counters rely on.
int ticks; template <int N> int ticket = ticks++; template <int N> struct Ticket { static int i; }; template <int N> int Ticket<N>::i = ticks++; int third_ticket() { return ticket<3>; } Ticket<5> fifth; Ticket<6> sixth;
// An instance of a static member is weak also if something uses it before the definition.
template <class T> struct Late { static int used, instantiated; };
extern template struct Late<long>;
int &late = Late<int>::used, &later = Late<long>::instantiated;
template <class T> int Late<T>::used = 1;
template <class T> int Late<T>::instantiated = 2;
template struct Late<int>;
template struct Late<long>;
// An address in a bit-field is only known at run time.
long object; struct Fields { long low : 8, high : 56; } fields = {(long)&object, 5}, field_array[2] = {{1}, {2, (long)&object}};
#if __cplusplus >= 202002L
// No destructor is registered if a constant expression can do the destruction, as in clang: there it may only read or
// write the object if that is const.
struct Quiet { int v; constexpr ~Quiet() { if (v) printf("~Quiet%d ", v); } };
struct AtRunTime { int v; constexpr ~AtRunTime() { v = 0; if (!__builtin_is_constant_evaluated()) printf("~AtRunTime "); } };
Quiet quiet{0}, loud{1}, computed{g(0)}; const Quiet const_quiet{0}; AtRunTime mutable_one{0}, in_array[2] = {{0}, {0}}; const AtRunTime const_one{0};
// Nor may it read or write a mutable member.
struct Counts { mutable int n = 0; constexpr Counts() {} constexpr ~Counts() { if (n) printf("~Counts%d ", n); } };
struct Holds { Counts c; int i = 0; };
const Counts counts, counts_array[2]; const Holds holds;
void quiet_locals() { static Quiet a{0}, b{2}; static AtRunTime c{0}; static const AtRunTime d{0}; thread_local Quiet e{0}; thread_local AtRunTime f{0}; static const Counts g; g.n = 6; }
#endif
// Values that are no constant expressions, but are known before any code runs.
namespace folded {
struct S { int a, b; } s; typedef unsigned long Address; void function() {}
extern Address number, member, code, offset; extern int *pointer, overflow; extern const char *behind; char chars[4];
struct Early { Early() { printf("%d %d %d %lu %d %d %d\n", number == (Address)&s + 1, member == (Address)&s.b, code == (Address)function, offset, pointer == &s.b, overflow, behind == (char *)((Address)chars + 9)); } } early;
Address number = (Address)&s + 1, member = (Address)&s.b, code = (Address)function, offset = (Address)&((S *)0)->b; int *pointer = (int *)((Address)&s + 4), overflow = 2147483647 + 1; const char *behind = chars + 9;
}
// Another initializer may have changed the temporary of a reference before it is read.
namespace changed_temporaries {
struct S { int a; };
int &&number = 7, set_number = (number = 9), from_number = number; S &&object = {3}; int set_object = (object.a = 4), from_object = object.a;
int (&&array)[2] = {1, 2}, set_array = array[1]++, from_array = array[1]; const int &constant = 5; int from_constant = constant;
int in_function() { static int &&local = 1; local = 2; static int from_local = local; return from_local; }
}
int main() {
  printf("%d %d %d %d %d\n", changed_temporaries::from_number, changed_temporaries::from_object, changed_temporaries::from_array, changed_temporaries::from_constant, changed_temporaries::in_function());
#if __cplusplus >= 202002L
  quiet_locals(); counts.n = 3; counts_array[1].n = 4; holds.c.n = 5;
#endif
  static Fields local_fields = {6, (long)&object}; printf("%d %d %d %d\n", fields.low == (signed char)(long)&object, int(fields.high), field_array[1].high == (long)&object, local_fields.high == (long)&object);
  printf("%d %d %d %d %d\n", chain<3>, Chain<2>::i, chain<4>, of_fixed<3>, from_chain);
  printf("%d %d %d %d %d %d\n", ticket<1>, ticket<2>, third_ticket(), ticket<4>, Ticket<6>::i, Ticket<5>::i);
  printf("%d %d %d %d %d %d %d %d\n", q.i, converted_q.i, in_member.q.i, in_both.q.i, in_function(), in_function(), Y::X::z.i, Y::many[1].i + Y::zero);
  printf("\nmain %d %d %d %d %d %d %ld %s\n", number, constant, *pointer, ref, copied, small, converted, text); printf("%s %s %s %d %d\n", kept.name, internal.name, moved.name, shared_number, shared_constant);
  { Pair local = {T("one"), T("two")}; static Pair fixed{T("five"), first}; T t[2] = {T("six"), "seven"}; printf("%s %s %s %s\n", local.b.name, pair.b.name, two[1].a.name, fixed.a.name); const T constant("constant"); }
  { S s, t; printf("%d %d\n", s.f(), t.f()); } for (int i = 1; i != 3; ++i) printf("once %d\n", once(i)); printf("%d %d %d %d %d %d\n", counter() + counter(), inline_counter() + inline_counter(), hidden_counter(), hidden_counter(), c_counter(), c_counter());
  for (int i = 0; i != 4; ++i) try { printf("retry %d\n", retry()); } catch (int e) { printf("caught %d\n", e); } attempts = 1; for (int i = 0; i != 2; ++i) try { printf("%s\n", failing().name); } catch (int e) { printf("caught %d\n", e); }
  printf("%d %d %d %f %d %d %d %s %d %d\n", trivial.i, trivials[1].i, ready, half, recursive(3), through_goto(2), table[1](0), address->name, member_value, Inline::counted);
}
