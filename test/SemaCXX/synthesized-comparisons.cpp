// Whether a < b is (a <=> b) < 0, or 0 < (b <=> a).
// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
#if !__has_builtin(__builtin_lt_synthesizes_from_spaceship) || !__has_builtin(__builtin_ge_synthesizes_from_spaceship)
#error
#endif
template <class T, class U = T>
constexpr int which = __builtin_lt_synthesizes_from_spaceship(T, U) + 2 * __builtin_le_synthesizes_from_spaceship(T, U) + 4 * __builtin_gt_synthesizes_from_spaceship(T, U) + 8 * __builtin_ge_synthesizes_from_spaceship(T, U);

struct Way { int operator<=>(const Way &) const; };
struct Other { int operator<=>(const Way &) const; };
struct Less { int operator<=>(const Less &) const; bool operator<(const Less &) const; };
struct OnlyLess { bool operator<(const OnlyLess &) const; };
struct ToInt { operator int() const; };
struct Changing { int operator<=>(Changing &); };
struct Deleted { int operator<=>(const Deleted &) const = delete; };
struct NoNumber { struct R {}; R operator<=>(const NoNumber &) const; };
struct Closer : ToInt { int operator<=>(const Closer &) const; bool operator>(int) const; };
static_assert(which<const Way &> == 15 && which<Way> == 15);
static_assert(which<Other, Way> == 15 && which<Way, Other> == 15 && which<Other> == 0);
static_assert(which<const Less &> == 14 && which<OnlyLess> == 0);
static_assert(which<int> == 0 && which<ToInt> == 0 && which<void> == 0);
static_assert(which<Changing &> == 15 && which<const Changing &> == 0);
static_assert(which<Deleted> == 0 && which<NoNumber> == 0 && which<Closer> == 15 && which<Closer, int> == 0);
