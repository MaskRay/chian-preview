// RUN: %S/Inputs/verify.py %s -std=c++20
// Constant expressions read only the active member of a union.
namespace std {
using size_t = decltype(sizeof(0));
template <class T, class... A> constexpr T *construct_at(T *p, A &&...a) { return ::new ((void *)p) T((A &&)a...); }
}
constexpr void *operator new(std::size_t, void *p) noexcept { return p; }
struct S { int a, b; };
union U { int i; float f; S s; int array[2]; };
union Scalars { int i; float f; unsigned bits : 3; };

constexpr int assigned(bool reads = true) { union { int i; float f; } u = {1}; u.f = 2; return reads ? u.i : 0; }
static_assert(assigned()); // expected-error {{not an integral constant expression}}
constexpr Scalars listed{1}, designated{.f = 2}, narrow{.bits = 5};
static_assert(listed.i == 1 && designated.f == 2 && narrow.bits == 5);
static_assert(listed.f); // expected-error {{not an integral constant expression}}
static_assert(designated.i); // expected-error {{not an integral constant expression}}
static_assert(narrow.i); // expected-error {{not an integral constant expression}}
struct Constructed { union { int i; float f; }; int k; constexpr Constructed() : f(1), k(2) {} };
static_assert(Constructed().f == 1 && Constructed().k == 2);
static_assert(Constructed().i); // expected-error {{not an integral constant expression}}
constexpr int copied() { Constructed a, b; a.i = 3; b = a; Constructed c = b; return c.f; }
static_assert(copied()); // expected-error {{not an integral constant expression}}
constexpr int part() { U u = {.i = 1}; u.s = S{1, 2}; return u.i; }
static_assert(part()); // expected-error {{not an integral constant expression}}
constexpr int whole() { U u = {.i = 1}; u.f = 1; S s = u.s; return s.a; }
static_assert(whole()); // expected-error {{not an integral constant expression}}
constexpr int updated(bool adds = true) { Scalars u = {1}; if (adds) u.f += 1; return 1; }
static_assert(updated()); // expected-error {{not an integral constant expression}}

// SFINAE sees it.
template <class T, class = void> constexpr bool has_value = false;
template <int> struct Int {};
template <class T> constexpr bool has_value<T, decltype((void)Int<T::f()>())> = true;
struct Bad { static constexpr int f() { return assigned(); } };
struct Good { static constexpr int f() { Scalars u = {1}; u.f = 2; u.i = 3; return u.i; } };
static_assert(!has_value<Bad> && has_value<Good>);

// Valid ways to make a member active.
constexpr bool valid() {
  U u = {.i = 1};
  u.f = 2;
  float &r = u.f;
  r = 3;
  if (u.f != 3) return false;
  u.array[1] = 4;
  if (u.array[1] != 4) return false;
  std::construct_at(&u.i, 5);
  if (u.i != 5) return false;
  std::construct_at(&u.s, 6, 7);
  if (u.s.b != 7) return false;
  U v = u, w = {.f = 1};
  w = v;
  if (w.s.a != 6) return false;
  // One list for the members of the member.
  union { S s; int i; } elided = {8, 9};
  return elided.s.b == 9;
}
static_assert(valid());
struct Outer { union { struct { union { int a; float b; }; int c; } x; float y; }; };
constexpr bool nested() {
  Outer o = {.y = 1}, p = {.y = 1};
  o.x = {.b = 2, .c = 3};
  p.x = o.x;
  p.x.a = 4;
  o.x.a = p.x.a;
  return o.x.a == 4 && p.x.c == 3;
}
static_assert(nested());
constexpr int inner(bool reads = true) { Outer o = {.y = 1}; o.x.b = 2; return reads ? o.x.a : 0; }
static_assert(inner()); // expected-error {{not an integral constant expression}}

// CWG2084: with an initializer for one member the others need no default constructor.
struct NoDefault { NoDefault(int); };
union Storage { char empty = 1; NoDefault value; };
Storage storage;
struct Holder { union { char empty{}; NoDefault value; }; int size = 2; };
static_assert(Holder().empty == 0 && Holder().size == 2);
template <class T> union Lazy { char empty{}; T value; constexpr Lazy() = default; };
static_assert(Lazy<NoDefault>().empty == 0);
union NoInitializer { char empty; NoDefault value; };
NoInitializer no_initializer; // expected-error {{call to implicitly-deleted default constructor of 'NoInitializer'}}
