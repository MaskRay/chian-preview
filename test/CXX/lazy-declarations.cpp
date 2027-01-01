// Declarations and bodies in headers are read when something uses them. With -fno-lazy-declarations they are read
// where they are, with the same object and the same errors for what is used. The object is the same, too, with
// -fskip-unused-declarations, which reads less.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: lamvil++ -std=c++20 -fno-clang -c lazy-declarations.cpp -o main.o && \
// RUN:   lamvil++ -std=c++20 -fno-clang -fno-lazy-declarations -c lazy-declarations.cpp -o all.o
// RUN: cmp main.o all.o && lamvil++ main.o -o main && ./main
// RUN: lamvil++ -std=c++20 -fno-clang -fskip-unused-declarations -c lazy-declarations.cpp -o used.o && cmp main.o used.o
// RUN: not lamvil++ -std=c++20 -fno-clang -DWRONG -fsyntax-only lazy-declarations.cpp 2> err
// RUN: not lamvil++ -std=c++20 -fno-clang -DWRONG -fsyntax-only -fno-lazy-declarations lazy-declarations.cpp 2> all.err
// RUN: cmp err all.err && FileCheck %s < err

// A declaration that nothing uses is not looked at, unless all are read where they are.
// RUN: lamvil++ -std=c++20 -fno-clang -DUNUSED -fsyntax-only lazy-declarations.cpp
// RUN: not lamvil++ -std=c++20 -fno-clang -DUNUSED -fsyntax-only -fno-lazy-declarations lazy-declarations.cpp 2>&1 | FileCheck %s --check-prefix=UNUSED

// C: functions, variables and string literals are in the order of the source, not in that in which they are read.
// RUN: lamvil -std=gnu17 -fno-clang -c order.c -o order.o && \
// RUN:   lamvil -std=gnu17 -fno-clang -fskip-unused-declarations -c order.c -o order-used.o && cmp order.o order-used.o
// RUN: lamvil -std=gnu17 -fno-clang -O2 -c order.c -o order.o && \
// RUN:   lamvil -std=gnu17 -fno-clang -O2 -fskip-unused-declarations -c order.c -o order-used.o && cmp order.o order-used.o

//--- order.c
#include "order.h"
int main(void) { return last() + *second() + *first() + *names[1] + table[0] + early() + after(); }
//--- order.h
static int table[] = {1, 2};
static const char *names[] = {"one", "two"};
static inline const char *first(void) { return "first"; }
static inline const char *second(void) { return "second"; }
static inline int last(void) {
  static int n = 3;
  return n;
}
// A gnu_inline definition that a function uses in front of it is read at the end of the file.
int puts(const char *);
extern int late(void);
static int early(void) { return late(); }
extern __inline__ __attribute__((__gnu_inline__)) int late(void) { return puts("late"); }
static __attribute__((__noinline__)) int after(void) { return puts("after"); }
//--- lazy-declarations.cpp
#include "unread.h"
#include "late.h"
# 1 "system.h" 1 3
namespace lib {
enum { Unused };
enum Color { Red, Green };
typedef int Int;
struct Late;
template <class T> T twice(T x) { return x + x; }
static inline int count(Color c) { return c + 1; }
inline int shared = 3;
struct Box {
  using value_type = Int;
  value_type v;
  value_type get() const { return v; }
  template <class T> T as() const { return T(v); }
  static int zero() { return 0; }
  int later() const;
};
inline int Box::later() const { return v + 1; }
// "inline" behind the class: the virtual table is made here, too.
struct Virtual { virtual int f() const; };
inline int Virtual::f() const { return 6; }
struct Late { int n; };
// Classes that were declared before are read for the definition of any member.
class Converts;
class Converts { public: using Int = long; operator Int() const; int n; };
class Destroyed;
class Destroyed { public: ~Destroyed(); };
template <class T> class Of;
template <class T> class Of { public: operator T() const; int n; };
// "x.operator->" names no member of the class around it, which would need the alias that is being read.
template <class T> T &&val();
template <class U> class Arrow {
  template <class T, class V = decltype(val<T>().operator->())> using En = V;
public:
  U i;
  template <class T = U> En<T> operator->() { return i.operator->(); }
  template <class T = U> En<const T> operator->() const { return i.operator->(); }
};
struct Pointer { Late *p; Late *operator->() const { return p; } };
// Declarations that say how a definition is emitted.
static void kept() __attribute__((used));
static void kept() {}
static void made() __attribute__((constructor));
static void made() {}
int weak() { return 4; }
int weak() __attribute__((weak));
extern int hidden_later;
int hidden_later = 5;
extern int hidden_later __attribute__((visibility("hidden")));
struct Kept { void f(); };
inline __attribute__((used)) void Kept::f() {}
// Inline functions that run before main, though nothing uses them.
// Reading a member must not read a later one of its name before it is declared.
struct Overloaded {
  static int map(int) { return 7; }
  static auto map(Int *) -> decltype(map(1)) { return 8; }
};
static int num_runs;
__attribute__((constructor)) static inline void runs() { ++num_runs; }
__attribute__((constructor)) void runs_later();
inline void runs_later() { ++num_runs; }
struct Runs { __attribute__((constructor)) static void f() { ++num_runs; } };
#ifdef UNUSED
void broken(Missing);
#endif
}
# 1 "user.h" 1
struct User {
  int v;
  int get() const { return v; }
  int deleted() = delete;
};
inline int unused(int x) { return x; }
inline int half(int x) { return x / 2; }
# 40 "lazy-declarations.cpp" 2

int main() {
  lib::Box b{20};
  lib::Late late{1};
  User u{4};
  // A statement of its own: parsing an expression with all() would look up adapt() before Holds is complete.
  late::Holds holds;
#ifdef WRONG
  // CHECK: lazy-declarations.cpp:49:{{.*}}deleted
  u.deleted();
#endif
  // UNUSED: system.h:{{.*}}Missing
  auto same = [](int x) { return x; };
  return !(lib::twice(b.get()) + lib::count(lib::Green) + lib::shared + b.as<long>() + lib::Box::zero() + b.later() +
               late.n + same(half(u.get())) + lib::Virtual().f() + lib::num_runs +
               lib::Overloaded::map(0) + holds.a + late::all() + late::Outer<int>::Member().n + late::twice_of(5) ==
           40 + 2 + 3 + 20 + 0 + 21 + 1 + 2 + 6 + 3 + 7 + 4 + 66 + 8 + 10);
}
lib::Converts::operator Int() const { return n; }
lib::Destroyed::~Destroyed() {}
bool befriended::Hints::Hint::valid(unsigned k) { return k == kind; }
template <class T> lib::Of<T>::operator T() const { return T(n); }
int arrow(lib::Arrow<lib::Pointer> &a) { return a->n; }
//--- unread.h
// Reading the class gives the enumeration a number, which must not be one that a lambda would get.
namespace other {
enum { Size };
template <int N> struct Sized {};
struct Unread : Sized<Size> {};
}

// A declaration behind a friend can name what the friend can. Only the complete class says that it has one.
namespace befriended {
class Key {
  enum class Secret { a };
  friend bool lower(Secret, Secret);
};
bool lower(Key::Secret, Key::Secret);
// The constructor of Hint is read before Hints is complete, and names a private type.
class Hints {
  enum Kind { width };
  struct Hint {
    Kind kind;
    Hint(Kind kind) : kind(kind) {}
    bool valid(unsigned);
  };
  Hint hint;
};
}
//--- late.h
// Looking for the definition of a template that only decltype calls would read its later overloads, and that of
// "adapt(T *)" needs the alias that is being read.
namespace late {
template <class I> int adapt(I first, I);
template <class C> int adapt(const C &c) { return c.size(); }
using Adapted = decltype(adapt((const char *)nullptr, (const char *)nullptr));
template <class T> Adapted adapt(T *p) { return adapt(p, p + 1); }
struct Holds { Adapted a = 4; };
template <class I> int adapt(I first, I) { return *first; }
inline int all() { return adapt("B"); }
// "final" makes no variable of this definition, which would wait for a use of that name.
template <class T> struct Outer { struct Member; };
template <class T> struct Outer<T>::Member final { int n = 8; };
static constexpr struct Doubles final { constexpr int operator()(int i) const { return 2 * i; } } doubles{};
static_assert(doubles(5) == 10);
// Made when main looks it up, and still in front of lib::shared, as in the source.
struct Twice { int operator()(int i) const { return 2 * i; } };
inline constexpr Twice twice_of{};
}
