// Which definitions of constants other files can use although nothing in this one does.
// RUN: clang++ -w -std=c++14 -c %s -o %t.o && nm %t.o | cut -c18- | sort > %t.14
// RUN: lamvil++ -fno-clang -w -std=c++14 -c %s -o %t.o && nm %t.o | cut -c18- | sort | diff %t.14 -
// RUN: clang++ -w -std=c++17 -c %s -o %t.o && nm %t.o | cut -c18- | sort > %t.17
// RUN: lamvil++ -fno-clang -w -std=c++17 -c %s -o %t.o && nm %t.o | cut -c18- | sort | diff %t.17 -
struct S { static const int only_here, no_constant, inline_here; static constexpr int in_class = 1, const_here = 2, not_defined = 3; };
constexpr int S::only_here = 7;
const int S::no_constant = 8;
constexpr int S::in_class;
const int S::const_here;
inline constexpr int S::inline_here = 9;

template <class T> struct P { static const int a, b, c; static constexpr int d = 1; };
template <> constexpr int P<char>::a = 6;
template <> inline constexpr int P<char>::b = 9;
template <class T> constexpr int P<T>::c = 5;
template struct P<int>;

template <class T> constexpr int f = 1;
template <> constexpr int f<char> = 2;
template <> inline int f<short> = 3;
template <> const int f<long> = 4;

// The evaluation adds the node of what the reference is bound to.
struct Referring { static constexpr const int &number = 7; };
int referred = Referring::number;
