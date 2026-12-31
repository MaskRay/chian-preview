// What a structured binding can be declared with, and where.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct B {
  int a, b;
};
B make();
int g;
template <class T> concept C = true;
int specifiers() {
  constexpr auto [a, b] = B{1, 2}; // expected-error {{structured binding declaration cannot be declared 'constexpr'}}
  inline auto [c, d] = make(); // expected-error {{structured binding declaration cannot be declared 'inline'}} expected-error 0-1 {{not allowed in block scope}}
  extern auto [e, f] = make(); // expected-error {{structured binding declaration cannot be declared 'extern'}} expected-error 0-1 {{cannot have an initializer}}
  C auto [i, j] = make(); // expected-error {{structured binding declaration cannot be declared with constrained 'auto'}}
  return a + b + c + d + e + f + i + j;
}
void types() {
  B [a, b] = make(); // expected-error {{structured binding declaration cannot be declared with type 'B'; declared type must be 'auto' or reference to 'auto'}}
  (void)(a + b);
}
void groups() {
  auto [a, b] = make(), [c, d] = make(); // expected-error {{structured binding declaration must be the only declaration in its group}}
}
void attributes() {
  auto [a alignas(8), b] = make(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
  auto [c, d [[no_unique_address]]] = make(); // expected-error {{attribute only applies to non-bit-field non-static data members}}
  auto [e [[gnu::section("s")]], f] = make(); // expected-error {{attribute only applies to functions, global variables}}
  auto [j [[gnu::mode(DI)]], k] = make(); // expected-error {{'gnu::mode' attribute only applies to variables, enums, typedefs}}
  auto [h [[maybe_unused]], i [[gnu::aligned(8), deprecated]] [[gnu::unused]]] = make();
}
void gnuAttribute() {
  auto [a __attribute__((unused)), b] = make(); // expected-error 1+ {{}}
}
struct S {
  auto [a, b] = make(); // expected-error {{structured binding declaration not permitted in this context}}
};
void loops(B (&all)[2]) {
  for (auto [x, y] = make() : all) // expected-error 1+ {{expected}}
    ;
  auto [] = make(); // expected-error {{type 'B' binds to 2 elements, but no names were provided}}
}
[[maybe_unused]] auto *[[]] pointer = &g;
auto &[[]] reference = g;
int [[]] number;
int valid(B (&all)[2]) {
  static auto [a, b] = make();
  thread_local auto [c, d] = make();
  const auto volatile &&[e, f] = make();
  auto [m, n]{make()};
  auto [o, p](make());
  int sum = 0;
  for (const auto &[x, y] : all)
    sum += x * y;
  for ([[maybe_unused]] auto x : all)
    ++sum;
  auto z = [q = 1] { return q; };
  return a + b + c + d + e + f + m + n + o + p + sum + z();
}
template <class T> int in_template(T x, int *q) {
  auto &&[a, b] = x;
  q[a] = 1;
  return b;
}
int i = in_template(make(), &g);
