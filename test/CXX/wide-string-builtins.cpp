// The functions for strings of wchar_t, from which libc++ makes std::char_traits<wchar_t>.
// RUN: %S/Inputs/compare.sh %s %t
#include <wchar.h>
extern "C" int printf(const char *, ...);
constexpr wchar_t text[] = L"ab\x100" L"c\0d", negative[] = {wchar_t(-1), 0};
constexpr int sign(int i) { return i < 0 ? -1 : i > 0; }
static_assert(__builtin_wcslen(text) == 4 && __builtin_wcslen(text + 5) == 1 && __builtin_wcslen(L"") == 0);
static_assert(__builtin_wcscmp(text, L"ab\x100" L"c") == 0 && sign(__builtin_wcscmp(text, L"ab\x1")) == 1 && sign(__builtin_wcscmp(L"a", text)) == -1);
static_assert(sign(__builtin_wcscmp(negative, L"a")) == (wchar_t(-1) < 0 ? -1 : 1));
static_assert(__builtin_wcsncmp(text, L"abc", 2) == 0 && __builtin_wcsncmp(text, L"ab\x100" L"c\0e", 7) == 0 && __builtin_wcsncmp(text, L"b", 0) == 0);
static_assert(sign(__builtin_wmemcmp(text, L"ab\x100" L"c\0e", 6)) == -1 && __builtin_wmemcmp(text, L"ab\x100" L"c\0e", 5) == 0);
static_assert(__builtin_wcschr(text, L'c') == text + 3 && __builtin_wcschr(text, L'd') == nullptr && __builtin_wcschr(text, 0) == text + 4 && __builtin_wcschr(negative, wchar_t(-1)) == negative);
static_assert(__builtin_wmemchr(text, L'd', 6) == text + 5 && __builtin_wmemchr(text, L'd', 5) == nullptr && __builtin_wmemchr(text, 0, 6) == text + 4);
static_assert(__is_same(decltype(__builtin_wcschr(text, 0)), wchar_t *) && __is_same(decltype(__builtin_wcslen(text)), decltype(sizeof 0)));
int main() {
  wchar_t s[8] = L"hello", *volatile p = s;
  printf("%zu %zu %d %d\n", __builtin_wcslen(p), wcslen(p + 1), sign(__builtin_wcscmp(p, L"help")), sign(wcsncmp(p, L"help", 3)));
  printf("%d %d %d\n", int(__builtin_wcschr(p, L'l') - p), int(__builtin_wmemchr(p, L'o', 5) - p), sign(__builtin_wmemcmp(p, L"hella", 5)));
}
