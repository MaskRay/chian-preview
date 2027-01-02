// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
// The same call can have another result behind a later declaration.
template <class T> char sized(T *, decltype(sizeof(T)) = 0);
template <class T> int sized(T *, ...);
template <class T> char sizedArgument(int, decltype(sizeof(T)) = 0);
template <class T> int sizedArgument(int, ...);
struct S;
S *p;
static_assert(sizeof(sized(p, 0)) == sizeof(int) && sizeof(sizedArgument<S>(0, 0)) == sizeof(int));
struct S {};
static_assert(sizeof(sized(p, 0)) == 1 && sizeof(sizedArgument<S>(0, 0)) == 1);

// A friend that is defined later has a return type then.
template <int> struct Flag { friend constexpr auto flag(Flag); };
template <int N> struct Set { friend constexpr auto flag(Flag<N>) { return N; } };
template <int N> char isSet(int, decltype(flag(Flag<N>())) = 0);
template <int N> int isSet(int, ...);
static_assert(sizeof(isSet<1>(0, 0)) == sizeof(int));
template struct Set<1>;
static_assert(sizeof(isSet<1>(0, 0)) == 1);
