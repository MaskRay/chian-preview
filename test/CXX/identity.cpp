// Files agree on the id of what they share, and not of what each has for itself. a.cpp and b.cpp see different
// headers in front of the same one; c.c is C.
// RUN: rm -rf %t && mkdir %t && cp %s %t/a.cpp && cp %s %t/b.cpp && cp %s %t/c.c
// RUN: lamvil++ -std=c++20 -fno-clang -fsyntax-only -print-references -DA %t/a.cpp | grep ' id ' > %t/a
// RUN: lamvil++ -std=c++20 -fno-clang -fsyntax-only -print-references %t/b.cpp | grep ' id ' > %t/b
// RUN: lamvil -fno-clang -fsyntax-only -print-references %t/c.c | grep ' id ' > %t/c
// RUN: cat %t/a %t/b %t/c | FileCheck %s
// What is declared in shared.h has the same id in both, and no two have one.
// RUN: grep '^shared.h' %t/a > %t/shared && grep '^shared.h' %t/b | diff %t/shared -
// RUN: sed 's/.* id //' %t/shared | sort | uniq -d | diff - /dev/null
// And what the two headers write in two ways.
// RUN: sed -n 's/.*: \(s_[a-z]*\): .* id /\1 /p' %t/a | sort -u > %t/spelled
// RUN: sed -n 's/.*: \(s_[a-z]*\): .* id /\1 /p' %t/b | sort -u | diff %t/spelled -
// RUN: grep -c . %t/spelled | grep -x 12

// a.cpp
// CHECK: own: function {{.*}} id [[OWN:[0-9a-f]+]]
// CHECK: constant: variable {{.*}} id [[CONSTANT:[0-9a-f]+]]
// CHECK: hidden: variable {{.*}} id [[HIDDEN:[0-9a-f]+]]
// An alias of two headers, and a class that one of the files only declares.
// CHECK: one.h:{{.*}}: T: type-alias {{.*}} id [[T:[0-9a-f]+]]
// CHECK: one.h:{{.*}}: Fwd: class {{.*}} id [[FWD:[0-9a-f]+]]
// CHECK: c: function {{.*}} id [[C:[0-9a-f]+]]
// CHECK: P: struct {{.*}} id [[P:[0-9a-f]+]]
// CHECK: x: field {{.*}} id [[X:[0-9a-f]+]]
// b.cpp
// CHECK-NOT: id [[OWN]]
// CHECK-NOT: id [[CONSTANT]]
// CHECK-NOT: id [[HIDDEN]]
// CHECK: two.h:{{.*}}: T: type-alias {{.*}} id [[T]]
// CHECK: two.h:{{.*}}: Fwd: class definition {{.*}} id [[FWD]]
// c.c: extern "C" meets C, and so do classes and their members.
// CHECK-NOT: id [[OWN]]
// CHECK: c.c:{{.*}}: own: function
// CHECK: c.c:{{.*}}: c: function {{.*}} id [[C]]
// CHECK: c.c:{{.*}}: P: struct {{.*}} id [[P]]
// CHECK: c.c:{{.*}}: x: field {{.*}} id [[X]]

static void own(void) {}
const int constant[2] = {1};
#ifdef __cplusplus
namespace {
int hidden;
}
#ifdef A
# 1 "one.h"
typedef int T;
class Fwd;
// The same declarations as two.h has, written in other ways.
void s_fn(int (*)(int));
void s_array(int *);
void s_const(int);
template <class K, class V> struct s_template;
template <class K, class V = int> struct s_template;
void s_default(s_template<int>);
int s_except(int) noexcept;
template <class U> auto s_decltype(U t) -> decltype(t + 1);
struct a_key_whose_name_alone_fills_a_good_part_of_a_key;
typedef a_key_whose_name_alone_fills_a_good_part_of_a_key K;
template <class Key, class Value> struct s_map;
void s_long(s_map<K, s_map<K, K>> &);
extern const volatile int s_volatile;
void block() {
  extern int s_variable;
  int s_function(int);
}
#else
# 1 "two.h"
using T = int;
class Fwd {
  int member;
};
typedef int F(int);
void s_fn(F);
typedef int Array[3];
void s_array(Array);
typedef const int C;
void s_const(C);
template <class K, class V = int> struct s_template;
void s_default(s_template<int, int>);
int s_except(int) noexcept(true);
template <class U> auto s_decltype(U u) -> decltype(u + 1);
struct a_key_whose_name_alone_fills_a_good_part_of_a_key;
typedef a_key_whose_name_alone_fills_a_good_part_of_a_key K;
template <class Key, class Value> struct s_map;
typedef s_map<K, s_map<K, K>> M;
void s_long(M &);
const volatile int s_volatile = 1;
extern int s_variable;
int s_function(int);
#endif
# 1 "shared.h"
void f(Fwd *, T);
template <class U> typename U::a r(U);
template <class U> typename U::b r(U);
template <class U> struct H {
  struct R;
  void m(U);
};
template <> struct H<int>::R {};
template <> struct H<char>::R {};
template <class... U> struct V {};
template <> struct V<> {};
enum { First };
// Aliases that name others twice do not make the key double at each step.
template <class T, class U> struct Two;
#define D(name, of) typedef Two<of, of> name;
D(A1, int) D(A2, A1) D(A3, A2) D(A4, A3) D(A5, A4) D(A6, A5)
D(A7, A6) D(A8, A7) D(A9, A8) D(A10, A9) D(A11, A10) D(A12, A11)
D(A13, A12) D(A14, A13) D(A15, A14) D(A16, A15) D(A17, A16) D(A18, A17)
D(A19, A18) D(A20, A19) D(A21, A20) D(A22, A21) D(A23, A22) D(A24, A23)
D(A25, A24) D(A26, A25) D(A27, A26) D(A28, A27) D(A29, A28) D(A30, A29)
void twice(A30);
namespace N {
extern "C" void c(int);
}
#else
void c(int);
#endif
struct P {
  int x;
};
