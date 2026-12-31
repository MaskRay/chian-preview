// The copies in a closure are const if its explicit object parameter is, which each instance decides.
// RUN: env CXXFLAGS=-std=c++23 %S/Inputs/compare.sh %s %t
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
// A copy of what is a reference to a const copy is const, too, so that it cannot be moved from.
struct Traced {
  Traced() {}
  Traced(const Traced &) { printf("copy "); }
  Traced(Traced &&) { printf("move "); }
  void use() const {}
};
template <class F> void moveIt(F f) {
  printf("| ");
  F moved = static_cast<F &&>(f);
  printf("\n");
}
template <class T> void nested(T x) {
  [x] { moveIt([x] { x.use(); }); }();
  [x] { [&x] { moveIt([x] { x.use(); }); }(); }();
  [=] { [&] { moveIt([=] { x.use(); }); }(); }();
  [=] { [&] { [=] { moveIt([=] { x.use(); }); }(); }(); }();
  [x]() mutable { [&x] { moveIt([=] { x.use(); }); }(); }();
  [x] { [&](auto) { moveIt([=] { x.use(); }); }(0); }();
  [&x] { moveIt([=] { x.use(); }); }();
}

struct Object {
  Traced x;
  void copies() {
    [*this] { moveIt([*this] {}); }();
    [*this] { moveIt([*this]() mutable {}); }();
    [*this] { [this] { moveIt([*this] {}); }(); }();
    [*this](auto) { moveIt([*this] {}); }(0);
    [*this]() mutable { moveIt([*this] {}); }();
    [this] { moveIt([*this] {}); }();
  }
  // The member for the inner copy is const, but not what the lambda does with it.
  int m = 0;
  int change() { return m += 10; }
  int changes() {
    return [*this] { return [*this]() mutable { return ++m + change(); }() * 100 + m; }();
  }
  int changesBehindPointer() {
    return [*this] { return [this] { return [*this]() mutable { return ++m + change(); }() * 100 + m; }(); }();
  }
  void constCopies() const {
    moveIt([*this]() mutable {});
    [*this]() mutable { moveIt([*this] {}); }();
  }
};

int main() {
  S s{3};
  int v = 1;
  show(s.own()), show(s.by_value()), show(s.around()), show(s.around_generic()), show(s.in_plain());
  printf("%d\n", int(s.in_mutable()()));
  show([v](this auto &&self) { return [&] { return __is_same(decltype((v)), const int &); }(); });
  show([v](this const auto &self) { return [&](auto) { return __is_same(decltype((v)), const int &) + 0 * v; }(1); });
  nested(Traced());
  nested<const Traced>(Traced());
  Object().copies();
  Object().constCopies();
  printf("%d %d\n", Object().changes(), Object().changesBehindPointer());
}
