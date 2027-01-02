// Each N is an error that clang and gcc have, too.
// RUN: seq 25 | xargs -I{} sh -c 'lamvil -fsyntax-only -fno-clang -DN={} %s 2>&1 | grep error: || echo {} is accepted' | sed 's/^[^ ]*c:/c:/' | FileCheck %s --implicit-check-not=accepted
// RUN: seq 30 40 | xargs -I{} sh -c 'lamvil -x c++ -std=c++20 -fsyntax-only -fno-clang -DN={} %s 2>&1 | grep error: || echo {} is accepted' | sed 's/^[^ ]*c:/c:/' | FileCheck %s --check-prefix=CXX --implicit-check-not=accepted
// RUN: lamvil -fsyntax-only -fno-clang %s 2>&1 | FileCheck %s --check-prefix=VALID --implicit-check-not=error:
// RUN: lamvil -x c++ -std=c++17 -fsyntax-only -fno-clang %s 2>&1 | FileCheck %s --check-prefix=VALID --implicit-check-not=error:
// RUN: printf 'int a;\n/* x\nint b;' > %t.c && not lamvil -fsyntax-only -fno-clang %t.c 2>&1 | FileCheck %s --check-prefix=COMMENT
// COMMENT: c:2:1: error: unterminated /* comment
#define STR(x) #x
#define VALUE(x) STR(x)
#define ERROR(x) _Pragma(STR(GCC error x))
#define CALL(x) x

#if N == 1
#pragma GCC error "a" VALUE(N)
// CHECK: c:[[@LINE-1]]:1: error: a1
#elif N == 2
#pragma GCC error("a" VALUE(N))
// CHECK: c:[[@LINE-1]]:1: error: a2
#elif N == 3
ERROR("in a macro")
// CHECK: c:[[@LINE-1]]:{{.*}} error: in a macro
#elif N == 4
#pragma GCC error 1
// CHECK: c:[[@LINE-1]]:1: error: #pragma GCC error takes a string
#elif N == 5
#if 1
#else
#elif 1
// CHECK: c:[[@LINE-1]]:1: error: #elif after #else
#endif
#elif N == 6
#if 0
#else
#else
// CHECK: c:[[@LINE-1]]:1: error: #else after #else
#endif
#elif N == 7
#undef defined
// CHECK: c:[[@LINE-1]]:1: error: 'defined' cannot be used as a macro name
#elif N == 8
#define F(a, b, a) 1
// CHECK: c:[[@LINE-1]]:{{.*}} error: macro F: duplicate macro parameter name
#elif N == 9
#define F(a, ) 1
// CHECK: c:[[@LINE-1]]:{{.*}} error: macro F: expected a parameter or ')'
#elif N == 10
#line 0x1
// CHECK: c:[[@LINE-1]]:7: error: expected a line number
#elif N == 11
#line 1 x
// CHECK: c:[[@LINE-1]]:9: error: invalid filename for a #line directive
#elif N == 12
#line 1 L"x"
// CHECK: c:[[@LINE-1]]:9: error: invalid filename for a #line directive
#elif N == 13
int a = 0x;
// CHECK: c:[[@LINE-1]]:9: error: invalid suffix 'x' on integer constant
#elif N >= 14 && N <= 19
#pragma GCC poison P
#if N == 14
int P;
// CHECK: c:[[@LINE-1]]:5: error: attempt to use a poisoned identifier
#elif N == 15
#ifdef P
// CHECK: c:[[@LINE-1]]:8: error: attempt to use a poisoned identifier
#endif
#elif N == 16
#define P
// CHECK: c:[[@LINE-1]]:9: error: attempt to use a poisoned identifier
#elif N == 17
#undef P
// CHECK: c:[[@LINE-1]]:8: error: attempt to use a poisoned identifier
#elif N == 18
int a = CALL(P);
// CHECK: c:[[@LINE-1]]:14: error: attempt to use a poisoned identifier
#elif N == 19
#if defined(P)
// CHECK: c:[[@LINE-1]]:13: error: attempt to use a poisoned identifier
#endif
#endif
#elif N == 20
#if 0x
// CHECK: c:[[@LINE-1]]:5: error: invalid number in a preprocessor condition
#endif
#elif N == 21
#if 1lul
// CHECK: c:[[@LINE-1]]:5: error: invalid number in a preprocessor condition
#endif
#elif N == 22
#if 1lL
// CHECK: c:[[@LINE-1]]:5: error: invalid number in a preprocessor condition
#endif
#elif N == 23
#if 1z
// CHECK: c:[[@LINE-1]]:5: error: invalid number in a preprocessor condition
#endif
#elif N == 24
int a = CALL(__has_include(<stddef.h>));
// CHECK: c:[[@LINE-1]]:14: error: '__has_include' must be used within a preprocessing directive
#elif N == 25
int a = __has_embed(__FILE__);
// CHECK: c:[[@LINE-1]]:9: error: '__has_embed' must be used within a preprocessing directive
#elif N == 30
#define and
// CXX: c:[[@LINE-1]]:9: error: expected the name of a macro
#elif N == 31
#undef and
// CXX: c:[[@LINE-1]]:8: error: expected the name of a macro
#elif N == 32
#ifdef and
// CXX: c:[[@LINE-1]]:8: error: expected the name of a macro
#endif
#elif N == 33
#if 0
#elifdef and
// CXX: c:[[@LINE-1]]:10: error: expected the name of a macro
#endif
#elif N == 34
#if defined(and)
// CXX: c:[[@LINE-1]]:13: error: expected the name of a macro
#endif
#elif N == 35
#if or
// CXX: c:[[@LINE-1]]:5: error: expected a value in a preprocessor condition
#endif
#elif N == 36
#if 'a'_x
// CXX: c:[[@LINE-1]]:5: error: character constant with a suffix in a preprocessor condition
#endif
#elif N == 37
#if 0x'1
// CXX: c:[[@LINE-1]]:5: error: invalid number in a preprocessor condition
#endif
#elif N == 38
#if u8'\1' - 2 < 0
#else
#error char8_t is unsigned
// CXX: c:[[@LINE-1]]:1: error: #error char8_t is unsigned
#endif
#elif N == 39
#if 1z == 1 && 1uz == 1
#error a suffix of C++
// CXX: c:[[@LINE-1]]:1: error: #error a suffix of C++
#endif
#elif N == 40
#if 1'u
// CXX: c:[[@LINE-1]]:5: error: invalid number in a preprocessor condition
#endif
#elif !defined(N)
#define HAS(x) __has_include(x)
#if !HAS(__FILE__) || !defined __has_embed
#error
#endif
#if (1 ? 2, 3 : 4) != 3 || 1ull - 2 < 0 || 1LLU - 2 < 0 || 1Lu - 2 < 0
#error
#endif
#ifdef __cplusplus
#if u8'\1' - 2 > 0 || u8'\xff' > 0
#error u8 characters are signed in C++17
#endif
#endif
#define BEFORE(a) int OLD = a;
#pragma GCC poison OLD
BEFORE(1)
#pragma GCC warning "w" VALUE(1)
// VALID: c:[[@LINE-1]]:1: warning: w1
// A value that is no alignment is ignored.
#pragma pack(3)
#pragma pack(push, 5)
struct S {
  char c;
  int i;
};
int is_8[sizeof(struct S) == 8 ? 1 : -1];
#endif
