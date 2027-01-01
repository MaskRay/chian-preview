// -fshort-wchar, for EFI: wchar_t is unsigned short, and L"" has the units of u"".
// RUN: lamvil -fno-clang -fshort-wchar -O0 %s -o %t && %t | FileCheck %s
// RUN: lamvil -fno-clang -fshort-wchar -O2 -std=c23 %s -o %t && %t | FileCheck %s
// RUN: lamvil -fno-clang -fshort-wchar -fno-short-wchar -E -dM -x c /dev/null | grep '__WCHAR_WIDTH__ 32'
// RUN: not lamvil -fno-clang -fshort-wchar -x c++ -c %s -o %t 2>&1 | grep 'fshort-wchar is not supported'
typedef __WCHAR_TYPE__ wchar_t;
int printf(const char *, ...);
#define SAME(a, b) _Static_assert((a) == (b), "")
SAME(sizeof(wchar_t), 2);
SAME(sizeof L"ab", 6);
SAME(sizeof L"\U0001F600", 6);
SAME(L'\xffff', __WCHAR_MAX__);
SAME(_Generic(L'a', unsigned short: 1, default: 0), 1);
SAME(_Generic(L"a", unsigned short *: 1, default: 0), 1);
SAME(__builtin_wcslen(L"abc"), 3);
#if L'\xffff' != 65535 || __WCHAR_MIN__ != 0
#error
#endif
wchar_t text[] = L"h\u00e9\U0001F600", cut[2] = L"xy";
const wchar_t *joined = L"ab" "cd";

// It is not wcslen() of the library, which counts units of 4 bytes.
unsigned length(const wchar_t *p) {
  unsigned n = 0;
  while (*p++)
    ++n;
  return n;
}
int main(void) {
  // CHECK: 68 e9 d83d de00 0 79 4
  for (unsigned i = 0; i != sizeof(text) / 2; ++i)
    printf("%x ", text[i]);
  printf("%x %u\n", cut[1], length(joined));
}
