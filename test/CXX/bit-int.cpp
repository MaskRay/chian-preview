// RUN: lamvil++ -std=c++20 -fno-clang -c %s -o %t.o && llvm-nm -j %t.o | FileCheck %s
// RUN: lamvil++ -std=c++20 -fno-clang %s -o %t && %t
// RUN: not lamvil++ -std=c++20 -fno-clang -fsyntax-only -DCOMPLEX %s 2>&1 | FileCheck %s --check-prefix=COMPLEX
// RUN: not lamvil++ -std=c++20 -fno-clang -fsyntax-only -ferror-limit=0 -DERR %s 2>&1 | FileCheck %s --check-prefix=ERR
template <class A, class B> inline constexpr bool same = false;
template <class A> inline constexpr bool same<A, A> = true;

// CHECK-DAG: {{^}}_Z5typesDB7_S_PS_PDU70_{{$}}
void types(_BitInt(7), _BitInt(7), _BitInt(7) *, unsigned _BitInt(70) *) {}
// CHECK-DAG: {{^}}_Z5widthILi12EEiDBT__{{$}}
template <int N> int width(_BitInt(N)) { return N; }
// CHECK-DAG: {{^}}_Z5widthILi13EEiDUT__{{$}}
template <int N> int width(unsigned _BitInt(N)) { return -N; }
// CHECK-DAG: {{^}}_Z4nextILi4EEiDUplT_Li1E_{{$}}
template <int N> int next(unsigned _BitInt(N + 1) v) { return v; }
// CHECK-DAG: {{^}}_Z5valueILDU9_300EEiv{{$}}
template <unsigned _BitInt(9) V> int value() { return V; }

template <class T> struct Width;
template <int N> struct Width<_BitInt(N)> { static constexpr int value = N; };
template <int N> struct Width<unsigned _BitInt(N)> { static constexpr int value = -N; };
static_assert(Width<_BitInt(9)>::value == 9 && Width<unsigned _BitInt(1)>::value == -1);

// As in the bitset of libc++.
template <unsigned long N> struct Bits {
  unsigned long word;
  constexpr int count() const { return __builtin_popcountg(static_cast<unsigned _BitInt(N)>(word)); }
};
static_assert(Bits<5>{~0ul}.count() == 5 && Bits<64>{~0ul}.count() == 64);

static_assert(same<__make_unsigned(_BitInt(7)), unsigned _BitInt(7)>);
static_assert(__is_integral(_BitInt(7)) && __is_signed(_BitInt(7)) && !__is_signed(unsigned _BitInt(7)));
static_assert(!__has_unique_object_representations(_BitInt(7)) && __has_unique_object_representations(_BitInt(8)));
struct NarrowBits { _BitInt(7) i : 7; _BitInt(7) j : 1; };
struct WideBits { _BitInt(7) i : 8; };
union WideMember { _BitInt(7) i : 8; };
static_assert(__has_unique_object_representations(NarrowBits) && !__has_unique_object_representations(WideBits));
static_assert(!__has_unique_object_representations(WideMember));
static_assert(same<decltype(5__wb), _BitInt(4)>);

template <class T> concept HasBitInt = requires { typename Width<unsigned _BitInt(sizeof(T) - 1)>; };
static_assert(HasBitInt<short> && !HasBitInt<char>);

int overloaded(int) { return 1; }
int overloaded(...) { return 2; }

#if 3__wb - 4__uwb < 0 || 3u__WB - 4 < 0 || 3__wbU - 4 < 0
#error
#endif
static_assert(same<decltype(3__uwb), unsigned _BitInt(2)> && same<decltype(3u__WB), decltype(3__wbU)>);

#ifdef ERR
// ERR: error: signed _BitInt must have a bit size of at least 2
_BitInt(1) one;
// ERR: error: unsigned _BitInt must have a bit size of at least 1
unsigned _BitInt(0) zero;
// ERR: error: '_BitInt(8)' is an invalid underlying type
enum E : _BitInt(8) {};
// ERR: error: constant expression evaluates to 300 which cannot be narrowed to type '_BitInt(9)'
_BitInt(9) narrowed{300};
// ERR: error: 1st argument must be a scalar unsigned integer type (was '_BitInt(9)')
int count = __builtin_popcountg(_BitInt(9)(1));
// ERR: error: {{.*}}suffix
auto two_u = 3uu__wb;
#endif

#ifdef COMPLEX
// COMPLEX: complex integer with a _BitInt is not supported yet
_Complex int number;
auto sum = number + _BitInt(9)(1);
#endif

// The library has no type information of them.
int thrown() {
  try {
    throw _BitInt(9)(7);
  } catch (unsigned _BitInt(9)) {
    return 1;
  } catch (_BitInt(9) v) {
    return v;
  }
}

int main() {
  types(0, 0, nullptr, nullptr);
  volatile unsigned long word = 0x3ff;
  return !(width(_BitInt(12)(0)) == 12 && width((unsigned _BitInt(13))0) == -13 && next<4>(33) == 1 && value<300>() == 300 &&
           Bits<7>{word}.count() == 7 && overloaded(_BitInt(9)(1)) == 1 && thrown() == 7);
}
