// RUN: %S/Inputs/verify.py %s -std=c++20
// Where a declaration cannot say what auto and the arguments of a class template are.
void (*pointer)(auto); // expected-error {{'auto' not allowed in function prototype}}
typedef void (*type)(auto); // expected-error {{'auto' not allowed in function prototype}}
using alias = void(auto); // expected-error {{'auto' not allowed in function prototype}}
template <void (*)(auto)> struct NoFunction {}; // expected-error {{'auto' not allowed in function prototype}}
void takesPointer(void (*f)(auto)); // expected-error {{'auto' not allowed in function prototype}}
auto lambda = [](auto (*f)(auto)) { return f; }; // expected-error {{'auto' not allowed in function prototype}}
auto new_type = (void (*)(auto))nullptr; // expected-error {{'auto' not allowed in function prototype}}
struct M {
  void f(auto);
  void (*p)(auto); // expected-error {{'auto' not allowed in function prototype}}
};
int result(int);
void returnsAuto(auto (*f)());
auto trailing = [](auto (*f)() -> auto) { return f; };
auto (*deduced)(int) = result;
auto (*deduced_trailing)(int) -> auto = result;

template <class T> struct Q {
  Q(T);
  Q(const Q &);
  Q f(Q);
  static Q g(Q (*)(Q));
};
template <class T> Q<T> Q<T>::f(Q) { return *this; }
void parameter(Q); // expected-error {{use of class template 'Q' requires template arguments}}
void parameters(int, const Q); // expected-error {{use of class template 'Q' requires template arguments}}
Q returned(); // expected-error {{use of class template 'Q' requires template arguments}}
auto returnedBehind() -> Q; // expected-error {{use of class template 'Q' requires template arguments}}
void (*pointer_to)(Q); // expected-error {{use of class template 'Q' requires template arguments}}
typedef Q R; // expected-error {{use of class template 'Q' requires template arguments}}
using S = Q; // expected-error {{use of class template 'Q' requires template arguments}}
auto in_lambda = [](Q q) {}; // expected-error {{use of class template 'Q' requires template arguments}}
template <class T> void inTemplate(T, Q); // expected-error {{use of class template 'Q' requires template arguments}}
Q q(1);
const Q c = 1;
auto *p = new Q(1);
auto t = Q(1), u = Q{1};
template <template <class> class T> void argument(T<int>);
void calls() { argument<Q>(1); }

template <class T> concept Any = true;
void bindings() {
  struct { int x, y; } a = {};
  auto [b, d] = a;
  Any auto [e, f] = a; // expected-error {{structured binding declaration cannot be declared with constrained 'auto'}}
  int nested[1][2] = {};
  for (const Any auto &[g, h] : nested) {} // expected-error {{structured binding declaration cannot be declared with constrained 'auto'}}
}

template <class... T> class List {};
template <class A, class... B> using Tail = List<B...>;
template <class A, class B = int> using Second = B;
template <class A, class B> struct Pair;
template <class... T> void f(Tail<T...>); // expected-error {{pack expansion used as argument for non-pack parameter of alias template}}
template <class... T> void g(Second<T...>); // expected-error {{pack expansion used as argument for non-pack parameter of alias template}}
template <class... T> void h(Tail<int, T...>, Pair<T...> *);

struct HasTemplate { template <class T> int get(T); template <class T> struct Type {}; };
template <class T> int member(T t) { return t.template get(1) // expected-error {{a template argument list is expected after a name prefixed by the template keyword}}
  + t.template get<int>(1); }
template <class T> int in_argument(T t) {
  return sizeof(Pair<int, decltype(t.template get)> *); // expected-error {{a template argument list is expected}}
}
template <template <class> class> struct TakesTemplate {};
template <class T> using Taken = TakesTemplate<T::template Type>;
Taken<HasTemplate> taken;

template <class T> constexpr T constant = 42;
template <class T> T *variable = nullptr;
template const int constant<int>;
template long constant<long>; // expected-error {{type 'long' of explicit instantiation of 'constant' does not match expected type 'const long'}}
template int **variable<int *>;
template int *variable<char>; // expected-error {{type 'int *' of explicit instantiation of 'variable' does not match expected type 'char *'}}
template <class T> auto deduced_value = T();
template int deduced_value<int>;
template int deduced_value<long>; // expected-error {{type 'int' of explicit instantiation of 'deduced_value' does not match expected type 'long'}}
template <class T> Any auto *const constrained = (T *)nullptr;
template char *const constrained<char>;

// Outside of its definition a template without arguments has no members either.
template <class T> struct Scoped {
  using type = T;
  struct In {};
  template <class U> using of = U;
};
Scoped::type scoped; // expected-error {{use of class template 'Scoped' requires template arguments}}
Scoped::In inner; // expected-error {{use of class template 'Scoped' requires template arguments}}
void qualified(typename Scoped::type); // expected-error {{use of class template 'Scoped' requires template arguments}}
int size = sizeof(Scoped::type); // expected-error {{use of class template 'Scoped' requires template arguments}}
int nested = sizeof(typename Scoped::type::type); // expected-error {{use of class template 'Scoped' requires template arguments}}
int member_alias = sizeof(typename Scoped::template of<int>); // expected-error {{use of class template 'Scoped' requires template arguments}}
void in_function() {
  Scoped::type local; // expected-error {{use of class template 'Scoped' requires template arguments}}
}
