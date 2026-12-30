// Templates in headers are skipped as long as nothing uses them.
// RUN: %S/Inputs/compare.sh %s %t
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <cstddef>
int main() {
  char b[20];
  std::strcpy(b, "abc");
  std::size_t n = std::strlen(b);
  std::printf("%zu %d %s\n", n, std::atoi("42"), b);
  std::int64_t v = 5;
  printf("%d\n", int(v));
  return 0;
}
