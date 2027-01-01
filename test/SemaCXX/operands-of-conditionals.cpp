// RUN: %S/Inputs/verify.py %s -std=c++20
// Type and value category of ?: where one operand is thrown, or is of the same class. expected-no-diagnostics
template <class A, class B> constexpr bool is = false;
template <class A> constexpr bool is<A, A> = true;
#define TYPE(e, ...) static_assert(is<decltype((c ? e)), __VA_ARGS__>)
using Array = int[3];
struct B {};
struct D : B {};
struct ToRef {
  operator int &();
};
extern Array array;
extern const B cb;
extern const D cd;
extern const double number;
extern const int integer;
extern bool c;
extern ToRef to_ref;
Array &&xarray();
B &&xb();
D &&xd();
int function(int);

TYPE(array : throw 1, int (&)[3]);
TYPE(throw 1 : xarray(), int (&&)[3]);
TYPE("ab" : throw 1, const char (&)[3]);
TYPE(function : throw 1, int (&)(int));
TYPE(&function : throw 1, int (*)(int));
TYPE(xb() : cb, const B);
TYPE(cb : xb(), const B);
TYPE(xd() : cb, const B &);
TYPE(number : to_ref, double);
TYPE(integer : to_ref, const int &);

static_assert(is<decltype((function)), int (&)(int)>);
static_assert(is<decltype((&function)), int (*)(int)>);
static_assert(is<decltype(function), int(int)>);
template <class T> T temp(T);
static_assert(is<decltype((temp<int>)), int (&)(int)>);
template <class T> constexpr int kind = 0;
template <class T> constexpr int kind<T &> = 1;
template <class T> constexpr int kind<T *> = 2;
static_assert(kind<decltype((function))> == 1 && kind<decltype((&function))> == 2);

// The qualifiers of an array are those of its elements.
namespace arrays_and_void {
bool c;
void *v;
const int (*a)[3];
volatile int (*b)[];
static_assert(__is_same(decltype(c ? a : v), const void *) && __is_same(decltype(c ? v : a), const void *));
static_assert(__is_same(decltype(c ? b : v), volatile void *));
static_assert(__is_same(decltype(c ? a : (volatile void *)v), const volatile void *));
} // namespace arrays_and_void
