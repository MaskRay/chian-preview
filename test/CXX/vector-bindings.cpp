// Structured bindings of the elements of vectors that have static storage, used in other functions.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
typedef int V __attribute__((ext_vector_type(4)));
typedef short W __attribute__((vector_size(8)));
V v = {1, 2, 3, 4};
W w = {5, 6, 7, 8};
auto [a, b, c, d] = v;
auto &[e, f, g, h] = w;
static const auto [i, j, k, l] = V{9, 10, 11, 12};
int sum() { return a + 10 * b + 100 * c + 1000 * d; }
int refs() { f = 20; return e + 10 * w[1] + 100 * g + 1000 * h; }
int constants() { auto add = [] { return i + 2 * j; }; return add() + 3 * k + 4 * l; }
template <class T> T inside() { static auto [x, y, z, u] = v; struct L { T f() { return x + 2 * y + 3 * z + 4 * u; } }; return L().f(); }
int main() { printf("%d %d %d %d\n", sum(), refs(), constants(), inside<int>()); }
