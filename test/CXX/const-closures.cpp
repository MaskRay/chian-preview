// The copies in a closure are const if its explicit object parameter is, which each instance decides.
// RUN: env CXXFLAGS=-std=c++23 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct S {
  int s;
  auto own() {
    return [*this](this auto &&self) {
      return __is_same(decltype((s)), const int &) + 2 * __is_same(decltype(this), const S *);
    };
  }
  auto by_value() const {
    return [*this](this const auto self) { return __is_same(decltype((s)), const int &); };
  }
  auto around() {
    return [=, *this](this auto &&self) { return [&] { return __is_same(decltype((s)), const int &); }(); };
  }
  auto around_generic() {
    return [=, *this](this auto &&self) { return [&](auto) { return __is_same(decltype((s)), const int &); }(1); };
  }
  auto in_plain() {
    return [*this] { return [&](auto) { return __is_same(decltype((s)), const int &); }(1); };
  }
  auto in_mutable() {
    return [*this]() mutable { return [&](auto) { return __is_same(decltype((s)), const int &); }(1); };
  }
};
template <class T> void show(T closure) {
  const T same = closure;
  printf("%d %d\n", int(closure()), int(same()));
}
int main() {
  S s{3};
  int v = 1;
  show(s.own()), show(s.by_value()), show(s.around()), show(s.around_generic()), show(s.in_plain());
  printf("%d\n", int(s.in_mutable()()));
  show([v](this auto &&self) { return [&] { return __is_same(decltype((v)), const int &); }(); });
  show([v](this const auto &self) { return [&](auto) { return __is_same(decltype((v)), const int &) + 0 * v; }(1); });
}
