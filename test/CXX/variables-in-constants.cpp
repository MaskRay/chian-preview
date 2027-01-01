// Static members and variables of templates that only constant expressions name are initialized.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
int sum;
struct Registrar {
  Registrar(int bit) { sum |= 1 << bit; }
};
template <auto *> struct Force {};

// The usual form: the class registers itself.
template <class T> struct Registered {
  static Registrar registrar;
  using use = Force<&registrar>;
};
template <class T> Registrar Registered<T>::registrar(0);
struct Plugin : Registered<Plugin> {};

template <int N> struct A { static Registrar r; };
template <int N> Registrar A<N>::r(N);
static_assert(&A<1>::r != nullptr);
enum { enumerator = &A<2>::r != nullptr };
int array[&A<3>::r ? 2 : 1];
Force<&A<4>::r> *pointer;
constexpr const Registrar *address = &A<5>::r;
struct Bits { int field : &A<6>::r ? 3 : 4; };
template <class T> concept C = &A<sizeof(T) + 6>::r != nullptr;
static_assert(C<char>);
void statements(int i) {
  if constexpr (&A<8>::r != nullptr)
    switch (i)
    case &A<9>::r != nullptr:;
}
template <int N> Registrar variable(N);
static_assert(&variable<10> != nullptr);

// Not these.
int size = sizeof(&A<20>::r);
template <int N> void unused() { static_assert(&A<N + 21>::r != nullptr); }
template <int N> struct Undefined { static Registrar r; };
static_assert(&Undefined<22>::r != nullptr);
extern template struct A<23>;
static_assert(&A<23>::r != nullptr);

namespace asks_if_constant {
constexpr int ask(int i) { return __builtin_is_constant_evaluated() ? i + 100 : i; }
// `from_floating` is no constant, though its value is known.
const double floating = 7.5; const int from_floating = (int)floating;
int from_literal = ask(1), from_folded = ask(from_floating), mixed = ask(1) + (int)floating;
// An offset from a null pointer is no constant, unlike the null pointer.
struct Pair { int a, b; }; int from_offset = (&((Pair *)0)->b != nullptr) + ask(1), from_null = ((int *)0 == nullptr) + ask(1);
inline int in_inline() { static int local = ask(from_floating); return local; }
template <class T> int in_template() { static T local = ask(from_floating); return local; }
}
int main() {
  printf("%d %d %d %d %d %d %d\n", asks_if_constant::from_literal, asks_if_constant::from_folded, asks_if_constant::from_offset, asks_if_constant::from_null, asks_if_constant::mixed, asks_if_constant::in_inline(), asks_if_constant::in_template<long>()); printf("%x\n", sum); }
