// __builtin_bswapg and __builtin_bitreverseg have the type of the operand, __builtin_iseqsig is ==.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
enum E : unsigned short { e = 0x1234 };
template <class T, class U> constexpr bool same = __is_same(T, U);
static_assert(same<decltype(__builtin_bswapg(e)), E> && same<decltype(__builtin_bitreverseg((signed char)1)), signed char> && same<decltype(__builtin_iseqsig(1.f, 1.0)), int>);
static_assert(__builtin_bswapg((signed char)-2) == -2 && __builtin_bswapg((short)0x0180) == -32767 && __builtin_bswapg(0x01020304) == 0x04030201 && __builtin_bswapg(true));
static_assert(__builtin_bitreverseg(true) && __builtin_bitreverseg((unsigned char)1) == 128 && __builtin_bitreverseg(1) == -2147483647 - 1 && __builtin_bitreverseg(2ul) == 1ul << 62);
static_assert(__builtin_iseqsig(1.5, 1.5f) && !__builtin_iseqsig(0.0, 1.0));
template <class T> void show(T v) { printf("%llx %llx\n", (unsigned long long)__builtin_bswapg(v), (unsigned long long)__builtin_bitreverseg(v)); }
int main() {
  show<signed char>(0x13), show<unsigned short>(0x8123), show<short>(0x1283), show(0x81234567), show(-5), show(0x0123456789abcdefl), show(e), show(true), show(u'\x1234');
  volatile double nan = __builtin_nan(""), one = 1;
  printf("%d %d %d\n", __builtin_iseqsig(nan, nan), __builtin_iseqsig(one, 1.0f), __builtin_iseqsig(one, nan));
}
