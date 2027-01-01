// -fchar8_t and -faligned-new, which are the default since C++20 and C++17, against clang.
// RUN: env CXXFLAGS="-std=c++17 -fchar8_t -fno-aligned-new" %S/Inputs/compare.sh %s %t
// RUN: env CXXFLAGS="-std=c++20 -fno-char8_t -fno-aligned-allocation" %S/Inputs/compare.sh %s %t
// RUN: env CXXFLAGS="-std=c++14 -fno-char8_t -fchar8_t -faligned-new -DNO_CHARACTER" %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
using Size = decltype(sizeof(0));
template <class T> void name(T) { printf("%s\n", __PRETTY_FUNCTION__); }
int operator""_length(const char *, Size n) { return n; }
#ifdef __cpp_char8_t
int operator""_length(const char8_t *, Size n) { return 100 + n; }
long feature = __cpp_char8_t;
char8_t letter = 'a';
#else
int char8_t = 1;
#endif
#ifdef __cpp_aligned_new
long aligned = __cpp_aligned_new;
#endif

struct alignas(64) Wide { int i; ~Wide() {} };
Wide *make(int n) { return n ? new Wide[n] : new Wide; }
void drop(Wide *one, Wide *more) {
  delete one;
  delete[] more;
}

int main() {
  name(u8"text");
  printf("%d %d\n", "ab"_length, u8"ab"_length);
#ifndef NO_CHARACTER
  name(u8'c');
#if u8'\xff' < 0
  printf("signed\n");
#endif
#endif
}
