// -fshort-enums: an enumeration without a fixed type is as small as its values allow. Also in C++.
// RUN: lamvil -fno-clang -fshort-enums -fmessage-length=0 -fsyntax-only %s
// RUN: lamvil -fno-clang -fshort-enums -x c++ -fsyntax-only %s
// RUN: lamvil -fno-clang -fshort-enums -fno-short-enums -DINT -fsyntax-only %s
#ifdef __cplusplus
#define _Static_assert static_assert
enum class Scoped { A };
enum Fixed : short { B };
static_assert(sizeof(Scoped) == 4 && sizeof(Fixed) == 2, "");
#endif
#ifdef INT
#define SIZE(n) 4
#else
#define SIZE(n) n
#endif
#define CHECK(name, size, ...) enum name { __VA_ARGS__ }; _Static_assert(sizeof(enum name) == (size), "")
CHECK(UChar, SIZE(1), A1 = 255);
CHECK(UShort, SIZE(2), A2 = 256, B2 = 65535);
CHECK(UInt, 4, A3 = 65536);
CHECK(ULong, 8, A4 = 1ll << 40);
CHECK(SChar, SIZE(1), A5 = -128, B5 = 127);
CHECK(Short, SIZE(2), A6 = -1, B6 = 128);
CHECK(Int, 4, A7 = -32769);
struct S { char c; enum UChar e; };
_Static_assert(sizeof(struct S) == SIZE(1) * 2, "");
