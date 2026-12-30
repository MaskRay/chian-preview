// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// Packs that an initializer of a capture declares.
template <class T> int k(T t) {
  T a[3] = {t, t, t};
  if ((a)[1]) { return 2; }
  (void)[u = t] { return u; };
  (void)[&](auto... p) { return (p + ... + t); };
  (void)[=](decltype((t)) jp) mutable { return jp; };
  return (a)[zz](1); // expected-error {{use of undeclared identifier 'zz}}
}
template<typename> void f() {
  []<typename... Ts>() -> void { [...us = Ts{}]{ (Ts(us), ...); }; }.template operator()<int, int>();
}
template void f<int>();
void take_by_ref(auto &...args) { [&...args = args] {}(); }
void take_by_value(auto &...args) { [...args = args] {}(); } // expected-error {{call to deleted constructor of 'X}}
struct X { X(); X(const X &) = delete; };
void foo() { X x; take_by_ref(x); take_by_value(x); }
template<int ...a> constexpr auto y = [z = a...] (auto F) { return F(z...); }; // expected-error {{ellipsis in pack init-capture must appear before the name of the capture}}
template <typename... Ts> void g(Ts... p1s) {
  (void)[&](auto... p2s) { ([&] { p1s; p2s; }, ...); };
}
template <typename... Ts> void g2(Ts... p1s) {
  (void)[&](auto... p2s) { [&] { p2s; }; }; // expected-error {{expression contains unexpanded parameter pack 'p2s}}
}
void f1() { g(); g(1); g2(1); }
