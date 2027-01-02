// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// A variable of a template is initialized if an expression names it, even if nothing reads it.
extern "C" int printf(const char *, ...);

int bits[4];
int note(int k) { return bits[k / 32] |= 1u << k % 32, k; }

template <int K> struct Member {
  static int plain, array[2];
  static inline int in_class = note(K + 2);
  static const int constant;
  static const int &reference;
  struct Nested {
    static int member;
  };
};
template <int K> int Member<K>::plain = note(K);
template <int K> int Member<K>::array[2] = {note(K + 1), 1};
template <int K> const int Member<K>::constant = note(K + 3);
template <int K> const int &Member<K>::reference = note(K + 4);
template <int K> int Member<K>::Nested::member = note(K + 5);
template <int K> int variable = note(K);
template <int K> inline int inline_variable = note(K);

// Nothing calls it.
void names() {
  (void)Member<0>::plain;
  (void)&Member<0>::array;
  (void)Member<0>::in_class;
  (void)Member<0>::constant;
  (void)Member<0>::reference;
  (void)Member<0>::Nested::member;
  (void)variable<6>;
  (void)&inline_variable<7>;
  false ? (void)variable<8> : void();
}
int in_initializer = true ? 1 : variable<9>;

// These only declare them.
int of_size = sizeof(variable<32>);
decltype(variable<33>) of_type = 1;
bool of_requires = requires { variable<34>; };
void discards() {
  if constexpr (false)
    (void)variable<35>;
}
template <class T> void isNoInstance() { (void)variable<36>; }

// A class that registers itself.
template <class T> struct Registered {
  static bool is_registered;
  Registered() { (void)is_registered; }
};
template <class T> bool Registered<T>::is_registered = (note(T::number), true);
struct First : Registered<First> {
  static constexpr int number = 64;
  First();
};
First::First() {}
struct Second : Registered<Second> { // Nothing creates one.
  static constexpr int number = 65;
};

int main() { printf("%x %x %x\n", bits[0], bits[1], bits[2]); }

// An unevaluated operand does not need the initializer, which has an error, unless the value decides what is valid.
namespace unevaluated {
template <class T> constexpr int v = T::missing;
template <class T> struct S { static constexpr int m = T::missing; };
template <class T> constexpr int size = sizeof(T);
struct C { char c; };
static_assert(sizeof(v<int> + 1) == sizeof(int));
static_assert(sizeof(decltype(S<int>::m + 1L)) == sizeof(long));
static_assert(sizeof(char[size<int>]) == sizeof(int));
static_assert(sizeof(C{size<int>}) == 1);
} // namespace unevaluated
