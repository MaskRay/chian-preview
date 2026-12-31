// #embed and __has_embed, in C and C++: the operands, where files are found, and the places that take the tokens.
// RUN: rm -rf %t && mkdir -p %t/dir && cd %t && cp %s a.c && printf 'jk\n\377' > dir/jk && printf '' > dir/empty && printf 1 > one
// RUN: lamvil -fno-clang -w -std=c23 --embed-dir=dir a.c -MD -MF deps -o c && ./c && FileCheck %s --check-prefix=DEPS < deps
// RUN: lamvil++ -x c++ -fno-clang -w -std=c++26 --embed-dir=dir a.c -o cxx && ./cxx
// The output of -E is the same program.
// RUN: lamvil -E -fno-clang -std=c23 --embed-dir=dir a.c -o b.c && lamvil -fno-clang -w -std=c23 b.c -o b && ./b
// RUN: seq 10 | xargs -I{} sh -c 'lamvil -E -fno-clang -std=c23 -DERRORS={} --embed-dir=dir a.c 2>&1 >/dev/null | grep -E "error:|device"' | FileCheck %s --check-prefix=ERR
// DEPS:      a.c
// DEPS-NEXT: dir/jk
// DEPS:      one

#if __has_embed(<jk>) != __STDC_EMBED_FOUND__ || __has_embed(<empty> suffix(x)) != __STDC_EMBED_EMPTY__
#error
#elif __has_embed(<jk> limit(0)) != 2 || __has_embed(<jk> clang::offset(4)) != 2 || __has_embed(<jk> limit(9)) != 1
#error
// Not found, an unknown parameter, and a file that is only next to this one.
#elif __has_embed("none") || __has_embed(<jk> x::y([{}])) || __has_embed(<one>)
#error
#endif

#define NAME <jk>
#define ONE 1
#define LIMIT __limit__(ONE)
unsigned char all[] = {
#embed <jk>
}, part[] = {
#embed NAME LIMIT clang::offset(ONE) prefix(ONE,) suffix(, ONE + 1) if_empty(#)
}, none[] = {
  7,
#embed <jk> clang::__offset__(100) prefix(#) suffix(#) if_empty(ONE, __LINE__)
};
_Static_assert(sizeof(all) == 4 && sizeof(part) == 3 && sizeof(none) == 3, "");

#define LAST(a, b, ...) (__VA_ARGS__)
int last = LAST(5,
#embed <jk>
);
struct S { int a; char b[2]; int c; } s = {
#embed <jk> limit(3) suffix(, 4)
};

#ifdef __cplusplus
// clang: the bytes are not too large for arrays of char, but for others.
#include <initializer_list>
char chars[] = {'a',
#embed <jk>
};
struct { signed char a[2][2]; } nested = {
#embed <jk>
};
std::initializer_list<char> list = {
#embed <jk>
};
static_assert(sizeof(chars) == 5);
#endif

int main() {
  int one =
#embed "one"
      ;
  return all[0] != 'j' || all[2] != '\n' || all[3] != 255 || part[0] != 1 || part[1] != 'k' || part[2] != 2 ||
         none[0] != 7 || none[1] != 1 || none[2] != 30 || last != 255 || s.a != 'j' || s.b[1] != '\n' || s.c != 4 ||
         one != '1';
}

#if ERRORS == 1
#embed <none>
#elif ERRORS == 2
#embed <jk> x::y(1) limit(1)
#elif ERRORS == 3
#embed <jk> limit(1) __limit__(1)
#elif ERRORS == 4
#embed <jk> limit(-1)
#elif ERRORS == 5
#embed <jk> limit(defined(X))
#elif ERRORS == 6
#embed <jk> prefix(([)])
#elif ERRORS == 7
#embed <jk> suffix
#elif ERRORS == 8
#embed <jk> 1
#elif ERRORS == 9
#if __has_embed(<jk> limit(1)
#endif
#elif ERRORS == 10
#embed "/dev/zero" limit(1)
#endif
// ERR:      a.c:[[#@LINE-21]]:1: error: 'none' file not found
// ERR-NEXT: error: unknown embed preprocessor parameter 'x::y'
// ERR-NEXT: error: cannot specify parameter 'limit' twice in the same '#embed' directive
// ERR-NEXT: error: invalid value '-1'; must be positive
// ERR-NEXT: error: 'defined' cannot appear within this context
// ERR-NEXT: error: expected ']'
// ERR-NEXT: error: expected '('
// ERR-NEXT: error: expected identifier
// ERR-NEXT: error: expected identifier
// ERR-NEXT: #embed of a device
