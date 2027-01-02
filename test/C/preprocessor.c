// The preprocessor. tools/compare-tokens.py compares it with clang's on whole
// projects; this has a case for each rule.
// RUN: rm -rf %t && mkdir %t && cd %t && cp %s a.c
// RUN: printf '#ifndef G\n#define G\nguarded\n#endif\n' > guard.h
// RUN: printf '#pragma once\nonce\n' > once.h
// RUN: mkdir d e && printf 'first __FILE__\n#include_next <next.h>\n' > d/next.h && printf 'second __INCLUDE_LEVEL__\n' > e/next.h
// RUN: lamvil -E -P -fno-clang -DOPT='a b' -Id -Ie a.c | FileCheck %s
// RUN: seq 8 | xargs -I{} sh -c 'lamvil -E -fno-clang -DERRORS={} -Id -Ie a.c 2>&1 >/dev/null | grep error:' | FileCheck %s --check-prefix=ERR
// RUN: lamvil -E -fno-clang -Id -Ie a.c | FileCheck %s --check-prefix=MARK
// -dM prints the macros at the end, as they are written but for the spaces.
// RUN: printf '#define M_C( x,y ,... )x##y /* */ +  #x\\\n "a  b"\n#define M_B(a...) (a)\n#define M_A\n#define M_D 1\n#undef M_D\n' > m.h
// RUN: lamvil -E -dM -fno-clang -DM_E=2 m.h | FileCheck %s --check-prefix=MACROS --implicit-check-not="e M_"
// MACROS:      {{^}}#define M_A {{$}}
// MACROS-NEXT: {{^}}#define M_B(a...) (a){{$}}
// MACROS-NEXT: {{^}}#define M_C(x,y,...) x##y + #x "a  b"{{$}}
// MACROS-NEXT: {{^}}#define M_E 2{{$}}
// MACROS-NOT:  __FILE__
// MACROS:      {{^}}#define __STDC__ 1{{$}}
// With a space wherever two tokens would become one.
// RUN: lamvil -E -P -fno-clang -Id -Ie a.c -o b.c && lamvil -count-tokens a.c -Id -Ie > a.n && lamvil -count-tokens b.c > b.n && cmp a.n b.n

#define STR(x) #x
#define XSTR(x) STR(x)
#define CAT(a, b) a##b
#define XCAT(a, b) CAT(a, b)
#define NAMED __packed__
#define EMPTY
1: OPT XSTR(OPT) STR( "a\n"  'b' OPT ) XCAT(CAT(x, 1), __LINE__) CAT(, y) CAT(z, )
// CHECK: 1: a b "a b" "\"a\\n\" 'b' OPT" x1[[#@LINE-1]] y z

// A name is not expanded in its own expansion, also as an argument.
#define f(x) f(x + 1) g
#define g f
#define h(x) x(h)
2: f(f(1)) (2) h(h) (3)
// CHECK: 2: f(f(1 + 1) f + 1) f (2) h(h) (3)

// A call goes over lines and out of a macro.
#define open f2(
#define f2(x, y) [x|y]
3: f2 (1,
  (2, 3)) f2
  EMPTY (4,) f2
// The last name is not followed by a parenthesis.
4: XSTR(f2) f2
// CHECK:      3: [1|(2, 3)]
// CHECK-NEXT: f2
// CHECK-NEXT: (4,) f2
// CHECK:      4: "f2" f2

#define V(fmt, ...) p(fmt, ## __VA_ARGS__)
#define N(args...) p(args)
#define O(x, ...) p(x __VA_OPT__(, [__VA_ARGS__] x ## x))
5: V(a) V(a, b, c) V(a,) N() N(1, 2) O(1) O(1, 2, 3) O(1,)
// CHECK: 5: p(a) p(a, b, c) p(a,) p() p(1, 2) p(1 ) p(1 , [2, 3] 11) p(1 )

// What gives no token at the ends of __VA_OPT__ is not an operand of ## outside.
#define LAST(x, y, ...) __VA_OPT__(a x) ## y __VA_OPT__(a y ## y) ## b
#define FIRST(x, y, ...) y ## __VA_OPT__(x a) b ## __VA_OPT__(y ## y a)
#define ALL(x, ...) b ## __VA_OPT__(x) ## c
VA_OPT: LAST(, , 1) LAST(, c, 1) LAST(1, c, 1) | FIRST(, , 1) FIRST(, c, 1) FIRST(1, c, 1) | ALL(, 1) ALL(1, 1) ALL(1)
// CHECK: VA_OPT: a a b a c a ccb a 1c a ccb | a b a c a bcc a c1 a bcc a | bc b1c bc

// # shows the white space in front of what gives no token.
#define SHOW(...) SHOW_TEXT(__VA_ARGS__)
#define SHOW_TEXT(...) #__VA_ARGS__
#define EMPTY
#define NOTHING()
#define EMPTY_PARAMS(p, q) SHOW(int p q*x p, q[p ## q][ p ## q])
SPACE: SHOW(int EMPTY*x) SHOW(int NOTHING() NOTHING()*x) SHOW(EMPTY x EMPTY) EMPTY_PARAMS(, ) SHOW([EMPTY])
// CHECK: SPACE: "int *x" "int *x" "x" "int *x , [][ ]" "[]"

// The space behind the comma of ", ## __VA_ARGS__" is that of the argument at the call.
#define AS_CALLED(...) SHOW(a, ## __VA_ARGS__)
#define CLOSE(...) SHOW(a,##__VA_ARGS__)
COMMA: AS_CALLED(x) CLOSE( x) CLOSE(
    x)
// CHECK: COMMA: "a,x" "a, x" "a, x"

// The end of a name is no prefix of a raw string.
#if 0
#define PATH DIR"it(" 'x'
#endif

// A raw string goes over lines in a directive, too.
#define RAW R"-(a
#error)"
)-" b
raw: STR(RAW) RAW
// CHECK:      raw: "RAW" R"-(a
// CHECK-NEXT: #error)"
// CHECK-NEXT: )-" b

6: __COUNTER__ __COUNTER__ STR(__COUNTER__) __FILE__ __FILE_NAME__ + EMPTY + -EMPTY- x EMPTY y
// CHECK: 6: 0 1 "__COUNTER__" "a.c" "a.c" + + - - x y

#include "guard.h"
#include "guard.h"
#include "once.h"
#include "./once.h"
#define NEXT <next.h>
#include NEXT
#include NEXT
// CHECK:      {{^}}guarded
// CHECK-NEXT: {{^}}once
// CHECK-NEXT: first "d/next.h"
// CHECK-NEXT: second 2
// CHECK-NEXT: first "d/next.h"
// CHECK-NEXT: second 2
// MARK: # 1 "a.c"
// MARK: # 3 "guard.h"
// MARK: # 1 "e/next.h"
// MARK: # {{[0-9]+}} "a.c"

// Values of conditions.
#if (-1 > 0u) != 1 || -1 >> 1 != -1 || 'a' != 97 || '\xff' >= 0 || 0x7fffffffffffffff + 1 > 0
#error arithmetic
#elif !defined f || defined(EMPTY) - 1 || (2 ? 3 : 1 / 0) != 3 || (0 && 1 / 0) || 10 - 2 - 3 != 5
#error operators
#elif !__has_include(<stddef.h>) || __has_include("none.h") || !__has_builtin(__builtin_memcpy)
#error queries
#elif !__has_builtin(__atomic_load) || !__has_builtin(printf) || __has_builtin(__builtin_none) || __has_builtin(main) || \
    __has_builtin(__builtin_char_memchr) || __has_builtin(__builtin_ia32_pause) || \
    __has_builtin(__builtin_neon_vld1_v)
#error builtins
#elif __has_attribute(__packed__) != 1 || !__has_attribute(NAMED) || !__has_attribute(musttail) || !__has_attribute(preserve_none) || !defined __x86_64__ || __STDC_VERSION__ != 201710L || undefined
#error predefined
#elifndef STR
#error
#else
7: right
#if 0
#else garbage /*
#error in a comment */
#endif
#endif
#if 0 // "
don't "
#if 1
#else
#endif
#error skipped \
#endif
#else
8: also
#endif
// CHECK:      7: right
// CHECK-NEXT: 8: also

#pragma push_macro("EMPTY")
#undef EMPTY
#define EMPTY full
9: EMPTY
#pragma pop_macro("EMPTY")
#pragma push_macro("")
10: [EMPTY]
_Pragma("pack(1)") 11: \
spli\
ced jalape\u00f1o /* */ 1.5e+3+1 a+++++b L"x" "a\
b" %:%: u8"é" ...
// Tokens that touch in the source stay so; those of a macro do not touch what is beside its use.
#define MINUS -
13: ---x=y -MINUS MINUS- MINUS
#line 77 "other.c"
12: __LINE__ __FILE__
// CHECK:      9: full
// CHECK:      10: []
// CHECK-NEXT: #pragma pack(1)
// CHECK-NEXT: 11: spliced
// CHECK-NEXT: jalapeño 1.5e+3+1 a+++++b L"x" "ab"
// CHECK-NEXT: %:%: u8"é" ...
// CHECK:      13: ---x=y - - - - -
// CHECK-NEXT: 12: 77 "other.c"
// MARK:       # 77 "other.c"

#if ERRORS == 1
#error one \
  two
#elif ERRORS == 2
V2 CAT(+, -)
#elif ERRORS == 3
f2(1)
#elif ERRORS == 4
#include "none.h"
#elif ERRORS == 5
#if 1 +
#endif
#elif ERRORS == 6
#define # x
#elif ERRORS == 7
#unknown
#elif ERRORS == 8
f2(
#endif
// ERR:      other.c:89:1: error: #error one
// ERR-NEXT: other.c:92:4: error: pasting formed '+-', an invalid preprocessing token
// ERR-NEXT: other.c:94:1: error: too few arguments for macro f2
// ERR-NEXT: other.c:96:1: error: 'none.h' file not found
// ERR-NEXT: other.c:98:8: error: expected a value in a preprocessor condition
// ERR-NEXT: other.c:101:9: error: expected the name of a macro
// ERR-NEXT: other.c:103:1: error: invalid preprocessing directive
// ERR-NEXT: other.c:105:1: error: unterminated arguments of macro f2
