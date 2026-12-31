// __builtin_common_type, from which libc++ makes std::common_type.
// RUN: %S/Inputs/verify.py %s -std=c++11
// RUN: %S/Inputs/verify.py %s -std=c++20
#if !__has_builtin(__builtin_common_type)
#error
#endif
struct None {};
template <class T> struct Has { using type = T; };
template <class...> struct common_type;
template <class... T> using common_type_t = typename common_type<T...>::type;
template <class... T> using Base = __builtin_common_type<common_type_t, Has, None, T...>;
template <class... T> struct common_type : Base<T...> {};
#define SAME(...) static_assert(__is_same(__VA_ARGS__), "")

SAME(Base<>, None);
SAME(Base<const int &>, Has<int>);
SAME(Base<int[2], const int *>, Has<const int *>);
SAME(Base<void (&)()>, Has<void (*)()>);
SAME(Base<const volatile char, short>, Has<int>);
SAME(Base<int, long, float>, Has<float>);
SAME(Base<int *, long *>, None);
SAME(Base<int *, long *, int>, None);
SAME(Base<void, const void>, Has<void>);
SAME(Base<void, int>, None);
SAME(Base<decltype(nullptr), int *>, Has<int *>);

// Specializations of the user, also for enumerations; one without a type or with a private one gives none.
enum E { e };
struct A { operator int(); };
struct B {};
struct C {};
template <> struct common_type<E, E> { using type = A; };
template <> struct common_type<A, B> { using type = C; };
template <> struct common_type<B, B> {};
template <> class common_type<C, C> { using type = int; };
SAME(Base<E>, Has<A>);
SAME(Base<const E &, E &&, B>, Has<C>);
SAME(Base<A, int>, Has<int>);
SAME(Base<B>, None);
SAME(Base<C>, None);
SAME(Base<A, C>, None);

// Conversions that are private or go both ways.
class Private { Private(int); };
SAME(Base<int, Private>, None);
struct Y;
struct X { operator Y(); };
struct Y { operator X(); };
SAME(Base<X, Y>, None);

// Since C++20 also what const lvalues have.
struct ConstOnly { operator int &() const &; operator int &() && = delete; };
#if __cplusplus >= 202002L
SAME(Base<ConstOnly, int &>, Has<int>);
#else
SAME(Base<ConstOnly, int &>, None);
#endif

template <class T, class U> struct Dependent { using type = __builtin_common_type<common_type_t, Has, None, T, U>; };
SAME(Dependent<char, long>::type, Has<long>);
__builtin_common_type<> few; // expected-error {{too few template arguments for}}
__builtin_common_type<int, Has, None> no_template; // expected-error {{template argument for template template parameter must be a class template or type alias template}}
