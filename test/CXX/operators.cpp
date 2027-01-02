// Operator functions, argument-dependent lookup and constexpr, against clang.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
namespace n {
struct V {
  int x, y;
};
enum Bits { one = 1, two = 2, four = 4 };
enum class Byte : unsigned char {};
constexpr Bits operator|(Bits a, Bits b) { return Bits(int(a) | int(b)); }
constexpr Byte operator|(Byte a, Byte b) { return Byte((unsigned char)(unsigned(a) | unsigned(b))); }
Byte &operator|=(Byte &a, Byte b) { return a = a | b; }
V operator+(const V &a, const V &b) { return {a.x + b.x, a.y + b.y}; }
V operator-(V a) {
  V r = {-a.x, -a.y};
  return r;
}
V operator-(V a, V b) { return a + -b; }
bool operator==(const V &a, const V &b) { return a.x == b.x && a.y == b.y; }
V &operator++(V &a) {
  ++a.x;
  return a;
}
V operator++(V &a, int) {
  V old = a;
  ++a;
  return old;
}
int norm(V v) { return v.x * v.x + v.y * v.y; }
int norm(V *v) { return -norm(*v); }
constexpr int limit = 10;
constexpr int square(int x) { return x * x; }
} // namespace n
int norm(double) { return 0; }
namespace conditional {
// Operands of one type are not promoted, but those with bit-fields are no lvalues here.
int f(char) { return 1; }
int f(int) { return 2; }
int f(short) { return 3; }
int f(bool) { return 4; }
struct B {
  unsigned char x : 3, y : 4;
  bool p : 1, q : 1;
};
void run(int n) {
  char c = 'x';
  const char d = 'y';
  B b{3, 9, true, false};
  auto z = n > 1 ? b.x : b.y;
  auto w = n ? b.p : b.q;
  printf("%d %d %d %d\n", f(n ? 'a' : 'b'), f(n ? c : d), f(n > 1 ? short(1) : short(2)), f(n ? true : false));
  printf("%d %d %d %d\n", int(sizeof z), z, f(w), int(sizeof(n ? 'a' : 'b')));
}
// The object with fewer qualifiers becomes like the other one, but a bit-field is copied.
void objects(bool c) {
  const int k = 5;
  int b = 2;
  volatile int v = 4;
  struct { int f : 3; } s{1};
  const int &x = c ? k : b, &y = c ? k : s.f;
  volatile int &z = c ? b : v;
  b = 7, v = 6, s.f = 2;
  printf("%d %d %d %d\n", x, &x == &b, y, z);
}
} // namespace conditional

// A class that is not complete can be an operand, as the stream of macros for logs.
namespace incomplete {
class Stream;
Stream &stream();
struct Voidify {
  void operator&(Stream &) { printf("and\n"); }
  void operator,(Stream &) { printf("comma\n"); }
};
enum Level { info };
void operator&(Level, Stream &) { printf("level and\n"); }
void operator,(Level, Stream &) { printf("level comma\n"); }
void run(bool is_off) {
  is_off ? (void)0 : Voidify() & stream();
  Voidify(), stream();
  info & stream();
  info, stream();
  printf("%d\n", &stream() == &stream());
}
class Stream {
} object;
Stream &stream() { return object; }
} // namespace incomplete
// A prvalue is no bit-field and not promoted like one, also if the condition is a constant.
namespace chosen_bit_field {
struct S { unsigned u : 5; long l : 9; } s = {3, 4};
void run() {
  printf("%d %d %d ", -1 < (true ? s.u : 1u), -1 < (false ? 1u : s.u), -1 < (s.u ? s.u : 1u));
  printf("%zu %zu\n", sizeof(+(true ? s.l : 1L)), sizeof(+s.l));
}
}
int main() {
  n::V a = {1, 2}, b = {3, 4};
  n::V c = a + b - -a;
  printf("%d %d %d %d\n", c.x, c.y, norm(c), norm(&c));
  printf("%d %d %d\n", a == b, a++ == n::V{1, 2}, (++a).x);
  n::Byte y = n::Byte(3);
  (y |= n::Byte(8)) |= n::Byte(16);
  printf("%d %d %d\n", int(y), n::one | n::four, n::one | 8);
  int s[n::limit];
  printf("%d %d %d\n", int(sizeof s), n::square(7), norm(1.5));
  conditional::run(1);
  incomplete::run(false);
  conditional::objects(false);
  chosen_bit_field::run();
  return 0;
}
