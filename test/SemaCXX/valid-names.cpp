// RUN: %S/Inputs/verify.py %s -std=c++20
// Which declaration a name stands for. expected-no-diagnostics

namespace base_named_as_namespace {
namespace a {
struct Base {};
int Base = 10;
struct Derived : Base {};
} // namespace a
namespace b {
struct x {};
namespace {
namespace x {
struct y : x {};
} // namespace x
} // namespace
} // namespace b
} // namespace base_named_as_namespace

namespace decltype_of_parameter {
template <decltype(auto) v, typename ParamT, typename ExprT> void f() {
  using U = decltype(v);
  using U = ParamT;
  using V = decltype((v));
  using V = ExprT;
}
template void f<0, int, int>();
struct X {};
template void f<X{}, X, const X &>();
template <auto x> auto &TempParamObject = x;
template void f<TempParamObject<X{}>, const X &, const X &>();
struct Y {
} y;
template void f<(y), Y &, Y &>();
constexpr Y z;
template void f<z, Y, const Y &>();
} // namespace decltype_of_parameter

namespace decltype_of_function_name {
template <typename T> struct check;
template <unsigned long N> struct check<const char[N]> {};
void foo() { check<decltype(__func__)>(); }
} // namespace decltype_of_function_name

namespace elaborated_types {
struct v {};
enum E { e };
struct s {
  int i;
  operator struct v() {
    return v();
  };
  operator enum E() { return e; }
};
void f() {
  (void)new struct s;
  (void)new enum E;
  (void)&s::operator struct v;
  (void)&s::operator enum E;
}
} // namespace elaborated_types

namespace members_of_ambiguous_bases {
class B {
public:
  int i;
  struct {
    struct {
      union {
        int j;
      };
    };
  };
  union {
    int k;
  };
};
class X : public B {};
class Y : public B {};
class Z : public X, public Y {
public:
  int a() { return X::i; }
  int b() { return X::j; }
  int c() { return X::k; }
  int d() { return this->X::j; }
};
} // namespace members_of_ambiguous_bases

namespace nullability {
struct Loc {
  int operator()(const char *_Nonnull f = __builtin_FILE()) const;
};
int f(int *_Nullable p, int *_Null_unspecified q) { return *p; }
// Of a class, between its attributes too.
template <class S> class _Nullable Owner;
template <class S> class [[deprecated]] _Nullable __attribute__((unused)) Owner {};
struct _Nullable Handle { int fd; };
int g(Handle h) { return h.fd; }
} // namespace nullability

namespace restrict_methods {
struct C {
  void f() __restrict {
    static_assert(__is_same(decltype(this), C *__restrict));
    (void)[this]() {
      static_assert(__is_same(decltype(this), C *__restrict));
      (void)[*this]() { static_assert(__is_same(decltype(this), const C *)); };
    };
  }
  void h() const __restrict;
};
void C::h() const __restrict { static_assert(__is_same(decltype(this), const C *__restrict)); }
} // namespace restrict_methods
// The first name before "::" is looked up in the class of the object.
namespace names_in_the_object {
struct Base {
  int n;
  void f();
};
template <class T> struct Box : Base {
  using Own = Box;
};
template <class U> int test(Box<int> b, Box<U> *p) {
  b.Box::Base::f(), b.Box::Own::Box::f();
  return b.Box::Box::n + p->Box::Box::Base::n;
}
int n = test(Box<int>(), new Box<char>());
} // namespace names_in_the_object
