// -code-completion-at=FILE:LINE:COLUMN prints the names that fit there and begin with what is in front of the cursor.
namespace lib {
int alpha;
inline namespace v1 {
void delta();
}
struct Base {
  int in_base;
};
template <class T> struct Box : Base {
  T value;
  T *get();
};
template <class T> struct List {
  T *begin();
  T *end();
  T *at(int index);
};
template <class T> struct Pointer {
  T *operator->();
  T &operator*();
};
template <class T> struct Reading {
  Pointer<T> next_item();
};
enum class Color { Red, Green };
} // namespace lib
struct Item {
  int weight, size;
};
struct Pair {
  Item first;
  int second;
};
#define ID(x) x

void member(lib::Box<Item> box) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):7 %s | xargs | FileCheck %s --check-prefix=MEMBER --match-full-lines
// MEMBER: COMPLETION: Base : struct (inherited) COMPLETION: Box : struct COMPLETION: get : T *get() COMPLETION: in_base : int in_base (inherited) COMPLETION: value : T value
  box.value = {};
}

void prefix(lib::Box<Item> box) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):10 %s | xargs | FileCheck %s --check-prefix=PREFIX --match-full-lines
// PREFIX: COMPLETION: in_base : int in_base (inherited)
  box.in_base = 1;
}

void arrow(lib::Pointer<Item> p) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):6 %s | xargs | FileCheck %s --check-prefix=ARROW --match-full-lines
// ARROW: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
  p->size = 1;
}

void loop(lib::List<Pair> list) {
  for (auto &e : list)
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):7 %s | xargs | FileCheck %s --check-prefix=LOOP --match-full-lines
// LOOP: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
    e.second = 1;
}

void array(Pair (&list)[3]) {
  for (auto &e : list)
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):7 %s | xargs | FileCheck %s --check-prefix=ARRAY --match-full-lines
// ARRAY: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
    e.second = 1;
}

void binding(lib::List<Pair> list) {
  for (auto &[item, n] : list)
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):10 %s | xargs | FileCheck %s --check-prefix=BINDING --match-full-lines
// BINDING: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
    item.size = 1;
}

template <class T> void dependent(lib::Box<T> box) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):7 %s | xargs | FileCheck %s --check-prefix=DEPENDENT --match-full-lines
// DEPENDENT: COMPLETION: Base : struct (inherited) COMPLETION: Box : struct COMPLETION: get : T *get() COMPLETION: in_base : int in_base (inherited) COMPLETION: value : T value
  box.value = T();
}

template <class T> struct Parent {
  T from_parent;
};
template <class T> struct Derived : Parent<T> {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):20 %s | xargs | FileCheck %s --check-prefix=THIS --match-full-lines
// THIS: COMPLETION: Derived : struct COMPLETION: Parent : struct (inherited) COMPLETION: f : void f() COMPLETION: from_parent : T from_parent (inherited) COMPLETION: late : T late
  void f() { this->from_parent = 1; }
  T late;
};

// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):14 %s | xargs | FileCheck %s --check-prefix=NAMESPACE --match-full-lines
// NAMESPACE: COMPLETION: Base : struct COMPLETION: Box : struct COMPLETION: Color : enum COMPLETION: List : struct COMPLETION: Pointer : struct COMPLETION: Reading : class COMPLETION: alpha : int alpha COMPLETION: delta : function COMPLETION: v1 : namespace
int i = lib::alpha;

// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):24 %s | xargs | FileCheck %s --check-prefix=ENUM --match-full-lines
// ENUM: COMPLETION: Green : enumerator COMPLETION: Red : enumerator
auto red = lib::Color::Red;

void macro(Pair pair) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):19 %s | xargs | FileCheck %s --check-prefix=MACRO --match-full-lines
// MACRO: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  int i = ID(pair.second);
}

int name(int parameter) {
  struct local_class {};
  int local_variable = parameter;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):13 %s | xargs | FileCheck %s --check-prefix=NAME --match-full-lines
// NAME: COMPLETION: local_class : struct COMPLETION: local_variable : int local_variable
  return local;
  int local_later;
}

// A macro that drops its argument, as assert() can.
#define DROP(x)
void dropped(Pair pair) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):13 %s | xargs | FileCheck %s --check-prefix=DROPPED --match-full-lines
// DROPPED: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  DROP(pair.second);
}

// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):45 %s | xargs | FileCheck %s --check-prefix=OFFSETOF --match-full-lines
// OFFSETOF: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
int offset = __builtin_offsetof(Pair, first.size);

void of_lambda() {
  auto local = [] { return Item(); };
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):11 %s | xargs | FileCheck %s --check-prefix=LAMBDA --match-full-lines
// LAMBDA: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
  local().size;
}

// Functions have a line for each overload. What is not public is hidden outside of the class.
class Origin {
  int own;

protected:
  int shared;

public:
  void hide(char);
};
struct Kinds : Origin {
  int (*callback)(int code, ...);
  const char *const names[3], *volatile other;
  static decltype(nullptr) null;
  enum Level { low } level;
  void hide(int depth = 1) const;
  template <class T> T &hide(T &);
  operator int() const;
};
void of_kinds(Kinds kinds) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):9 %s | xargs -d '\n' | FileCheck %s --check-prefix=KINDS --match-full-lines
// KINDS: COMPLETION: Kinds : struct COMPLETION: Level : enum COMPLETION: Origin : class (inherited) COMPLETION: callback : int (*callback)(int code, ...) COMPLETION: hide : void hide(int depth = 1) const COMPLETION: hide : T &hide(T &) COMPLETION: level : Level level COMPLETION: low : enumerator COMPLETION: names : const char *const names[3] COMPLETION: null : decltype(nullptr) null COMPLETION: other : const char *volatile other COMPLETION: own : int own (inherited) (hidden) COMPLETION: shared : int shared (inherited) (hidden)
  kinds.size;
}

// In the arguments of a call, the functions that it can mean come behind the names. <> is the parameter for the cursor.
namespace shapes {
struct Shape {
  using size_type = unsigned long;
  Shape(int width, int height = 1);
  size_type area(size_type scale) const;
  void area(char);
  template <class T> T &as(T &to, const T &other = T());
  static int count(int (*filter)(char), ...);
};
void draw(const Shape &shape, int depth);
} // namespace shapes
void draw(int);
void of_calls(shapes::Shape shape, const shapes::Shape fixed, int (*pointer)(int, char)) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):14 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=MEMBERS --match-full-lines
// MEMBERS: OVERLOAD: size_type area(<size_type scale>) const OVERLOAD: void area(<char>)
  shape.area(1);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):14 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=CONST --match-full-lines
// CONST: OVERLOAD: size_type area(<size_type scale>) const
  fixed.area(1);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):24 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=TEMPLATE --match-full-lines
// TEMPLATE: OVERLOAD: T &as(T &to, <const T &other = T()>)
  shape.as<int>(depth, 2);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):24 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=VARIADIC --match-full-lines
// VARIADIC: OVERLOAD: int count(int (*filter)(char), ...)
  shape.count(nullptr, 2);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):15 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=ADL --match-full-lines
// ADL: OVERLOAD: void draw(const Shape &shape, <int depth>)
  draw(shape, 2);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):14 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=POINTER --match-full-lines
// POINTER: OVERLOAD: int (int, <char>)
  pointer(1, 2);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):31 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=NESTED --match-full-lines
// NESTED: OVERLOAD: void draw(<int>)
  pointer(fixed.area(1), draw(1));
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):26 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=CONSTRUCTOR --match-full-lines
// CONSTRUCTOR: OVERLOAD: Shape(int width, <int height = 1>)
  shapes::Shape other(1, 2);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):20 %s | FileCheck %s --check-prefix=IN_LAMBDA
// IN_LAMBDA-NOT: OVERLOAD
  draw([] { return 1; }());
}

// What depends on a parameter comes from the primary template, and what the analysis cannot say from the source.
template <class T> struct Wrapper {
  Wrapper(T *first, int count = 1);
  template <class U> Wrapper(const U &from, T *first, T *last);
  const T *get(unsigned index) const;
};
template <class T> void of_likely_calls(Wrapper<T> w, Item item) {
  auto scale = [](T value, int by) { return value * by; };
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):9 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=LIKELY --match-full-lines
// LIKELY: OVERLOAD: const T *get(<unsigned index>) const
  w.get(1);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):29 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=LIKELY_NEW --match-full-lines
// LIKELY_NEW: OVERLOAD: Wrapper(T *first, <int count = 1>) OVERLOAD: Wrapper(const U &from, <T *first>, T *last)
  Wrapper<T> other(nullptr, 2);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):12 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=LIKELY_LAMBDA --match-full-lines
// LIKELY_LAMBDA: OVERLOAD: auto operator()(T value, <int by>) const
  scale(1, 2);
}

// The class is deduced.
int *pointer;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):24 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=DEDUCED --match-full-lines
// DEDUCED: OVERLOAD: Wrapper(<T *first>, int count = 1) OVERLOAD: Wrapper(<const U &from>, T *first, T *last)
auto deduced = Wrapper(pointer);

// Initializers of a base and of a member with the name of a parameter, and a delegating constructor.
template <class T> struct Part : Wrapper<T> {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+4):40 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=BASE_INIT --match-full-lines
// BASE_INIT: OVERLOAD: Wrapper(T *first, <int count = 1>) OVERLOAD: Wrapper(const U &from, <T *first>, T *last)
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):58 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=MEMBER_INIT --match-full-lines
// MEMBER_INIT: OVERLOAD: Wrapper(T *first, <int count = 1>) OVERLOAD: Wrapper(const U &from, <T *first>, T *last)
  Part(int pair) : Wrapper<T>(nullptr, 1), pair(nullptr, pair) {}
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):17 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=DELEGATING --match-full-lines
// DELEGATING: OVERLOAD: Part(<int pair>) OVERLOAD: Part()
  Part() : Part(1) {}
  Wrapper<int> pair;
};

// Lists in braces: the elements of an aggregate, or constructors.
namespace std {
template <class T> struct initializer_list {
  const T *first;
  decltype(sizeof(0)) count;
};
}
struct Row : lib::Base {
  const char *title;
  int cells[sizeof(int)], : 3;
  union {
    int number;
    float real;
  };
};
struct Many {
  Many(std::initializer_list<int> list);
  Many(int count, int value);
};
struct Table {
  Row row;
  Table();
};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):26 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=AGGREGATE --match-full-lines
// AGGREGATE: OVERLOAD: Row{lib::Base, <const char *title>, int cells[sizeof(int)], {}}
Table::Table() : row{{}, nullptr} {}
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):39 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=RETURNED --match-full-lines
// RETURNED: OVERLOAD: Row{lib::Base, const char *title, int cells[sizeof(int)], <{}>}
Row make_row() { return {{}, "", {1}, 2}; }
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):33 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=NESTED_LIST --match-full-lines
// NESTED_LIST: OVERLOAD: Base{<int in_base>}
const Row rows[] = {{{}, ""}, {{1}, ""}};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):14 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=MANY --match-full-lines
// MANY: OVERLOAD: Many{std::initializer_list<int> list} OVERLOAD: Many{int count, <int value>}
Many many{1, 2};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):41 %s | grep . | xargs -d '\n' | FileCheck %s --check-prefix=DESIGNATOR --match-full-lines
// DESIGNATOR: COMPLETION: first : Item first COMPLETION: second : int second OVERLOAD: Pair{Item first, <int second>}
auto pair_list = new Pair{.first = {}, .second = 1};
template <class T> struct Link {
  T value;
  Link *next;
};
template <class T> Link<T> *append(T t) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):25 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=LIKELY_LIST --match-full-lines
// LIKELY_LIST: OVERLOAD: Link{T value, <Link *next>}
  return new Link<T>{t, nullptr};
}

// A loop without braces that ends with an else.
void loop_with_else(lib::List<Item> &items) {
  for (auto &item : items)
    if (items.begin())
      return;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):19 %s | xargs | FileCheck %s --check-prefix=LOOP_ELSE --match-full-lines
// LOOP_ELSE: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
    else if (item.size)
      return;
}
// The definition is read when something needs it, also in a local class.
class Declared;
class Declared {
public:
  int member;
};
void declared_class() {
  struct Local {
    Declared *d;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):25 %s | xargs | FileCheck %s --check-prefix=DECLARED --match-full-lines
// DECLARED: COMPLETION: Declared : class COMPLETION: member : int member
    int f() { return d->member; }
  };
}
// Before C++20, decltype cannot have a lambda.
void result_of_lambda() {
  auto make = [](int size) -> Item * { return nullptr; };
// RUN: lamvil++ -std=c++17 -fno-clang -code-completion-at=%s:%(line+2):12 %s | xargs | FileCheck %s --check-prefix=LAMBDA_RESULT --match-full-lines
// LAMBDA_RESULT: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
  make(1)->size = 0;
}
// A member function of a base, before anything else needs the base.
struct Reader : lib::Reading<Item> {
  void read();
};
void Reader::read() {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):16 %s | xargs | FileCheck %s --check-prefix=OF_BASE --match-full-lines
// OF_BASE: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
  next_item()->size = 0;
}
// operator-> of a class that has no operator*, and returns another class.
struct Handle {
  lib::Pointer<Item> operator->();
};
void handle(Handle h) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):6 %s | xargs | FileCheck %s --check-prefix=HANDLE --match-full-lines
// HANDLE: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
  h->size = 0;
}
// Values behind a designator.
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):32 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=FIELD_LIST --match-full-lines
// FIELD_LIST: OVERLOAD: Item{int weight, <int size>}
Pair field_list = {.first = {1, 2}, .second = 3};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):32 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=FIELD --match-full-lines
// FIELD: OVERLOAD: Pair{Item first, <int second>}
Pair field_value = {.second = 3};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):33 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=ELEMENT_LIST --match-full-lines
// ELEMENT_LIST: OVERLOAD: Item{int weight, <int size>}
Item item_array[3] = {[1] = {1, 2}};
// Lists in braces as an argument, also in another one, and behind "=".
void takes_list(int i, const Pair &pair);
template <class T> struct Stack {
  Stack(std::initializer_list<T> list);
  void push(const T &value);
};
void lists(Pair pair, Stack<Pair> stack) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):22 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=ARGUMENT_LIST --match-full-lines
// ARGUMENT_LIST: OVERLOAD: Pair{Item first, <int second>}
  takes_list(1, {{}, 2});
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):22 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=ARGUMENT_INNER --match-full-lines
// ARGUMENT_INNER: OVERLOAD: Item{int weight, <int size>}
  takes_list(1, {{1, 2}, 2});
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):15 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=ASSIGNED_LIST --match-full-lines
// ASSIGNED_LIST: OVERLOAD: Pair{Item first, <int second>}
  pair = {{}, 2};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):19 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=PUSHED --match-full-lines
// PUSHED: OVERLOAD: Pair{Item first, <int second>}
  stack.push({{}, 2});
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):16 %s | grep OVERLOAD | xargs -d '\n' | FileCheck %s --check-prefix=LIST_ELEMENT --match-full-lines
// LIST_ELEMENT: OVERLOAD: Pair{Item first, <int second>}
  stack = {{{}, 2}, {{}, 3}};
}
// Deduced types of local variables, and macros.
#define my_constant 1
#define my_macro(a, ...) a
template <class T> void deduced_types(lib::List<Item> my_list, T t) {
  auto my_dependent = t;
  auto [my_size, my_weight] = Item();
  for (const auto &my_item : my_list) {
    auto **my_pointer = &pointer;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):8 %s | xargs | FileCheck %s --check-prefix=DEDUCED_TYPES --match-full-lines
// DEDUCED_TYPES: COMPLETION: my_constant : macro COMPLETION: my_dependent : auto my_dependent COMPLETION: my_item : const Item &my_item COMPLETION: my_list : lib::List<Item> my_list COMPLETION: my_macro : my_macro(a, ...) COMPLETION: my_pointer : int **my_pointer COMPLETION: my_size : int my_size COMPLETION: my_weight : int my_weight
    my_;
  }
}

// The end of an initializer is missing.
#ifdef INITIALIZER
struct Owner {
  Item item;
  Owner(Pair pair);
};
// RUN: lamvil++ -DINITIALIZER -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):37 %s | xargs | FileCheck %s --check-prefix=INITIALIZER --match-full-lines
// INITIALIZER: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second OVERLOAD: Item() OVERLOAD: Item(<const Item &>) OVERLOAD: Item(<Item &&>)
Owner::Owner(Pair pair) : item(pair. {}
#endif

// A constructor in a class has no body yet.
#ifdef NO_BODY
template <class T> struct Members : lib::List<T>, Item {
  static int shared;
  int first, second;
// RUN: lamvil++ -DNO_BODY -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):25 %s | xargs | FileCheck %s --check-prefix=MEMBER_NAME --match-full-lines
// MEMBER_NAME: COMPLETION: Item : struct COMPLETION: List : struct COMPLETION: first : int first COMPLETION: last : T last
  Members() : second(1),
  T last;
};
struct Owner {
  Item item;
  Owner(Pair pair)
// RUN: lamvil++ -DNO_BODY -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):19 %s | xargs | FileCheck %s --check-prefix=NO_BODY --match-full-lines
// NO_BODY: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second OVERLOAD: Item() OVERLOAD: Item(<const Item &>) OVERLOAD: Item(<Item &&>)
      : item(pair.
  void later();
};
#endif

// Behind a dependent type, and where only some names can be.
template <class T> struct Holder {
  using held = T;
  static int shared;
};
namespace lib_alias = lib;
template <class T> void wanted_names(int my_first) {
  int my_second;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):14 %s | xargs | FileCheck %s --check-prefix=DEPENDENT_SCOPE --match-full-lines
// DEPENDENT_SCOPE: COMPLETION: Holder : struct COMPLETION: held : type-alias COMPLETION: shared : int shared
  Holder<T>::shared = 1;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):13 %s | xargs | FileCheck %s --check-prefix=CAPTURE --match-full-lines
// CAPTURE: COMPLETION: l : auto l COMPLETION: my_first : int my_first COMPLETION: my_second : int my_second
  auto l = [my_first] {};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):19 %s | xargs | FileCheck %s --check-prefix=NAMESPACES --match-full-lines
// NAMESPACES: COMPLETION: lib : namespace COMPLETION: lib_alias : namespace COMPLETION: shapes : namespace COMPLETION: std : namespace
  using namespace lib;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):11 %s | xargs | FileCheck %s --check-prefix=TAG --match-full-lines
// TAG: COMPLETION: Item : struct
  struct It *tag;
}

template <class T> void dependent_pointer(Holder<T> *my_holder, bool b) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+3):13 %s | xargs | FileCheck %s --check-prefix=AUTO_POINTER --match-full-lines
// AUTO_POINTER: COMPLETION: Holder : struct COMPLETION: held : type-alias COMPLETION: shared : int shared
  if (auto *p = b ? my_holder : nullptr)
    (b, p)->shared = 1;
}

// Enumerators of the value of a switch.
namespace lib {
enum class Shade { dark, light };
struct Painted {
  enum Side { side_left, side_right };
};
}
void switches(lib::Shade shade, lib::Painted::Side side) {
  switch (shade) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):8 %s | grep Shade:: | xargs | FileCheck %s --check-prefix=SCOPED --match-full-lines
// SCOPED: COMPLETION: dark : lib::Shade::dark COMPLETION: light : lib::Shade::light
  case lib::Shade::dark:
    switch (side) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):10 %s | grep side_ | xargs | FileCheck %s --check-prefix=UNSCOPED --match-full-lines
// UNSCOPED: COMPLETION: side_left : lib::Painted::side_left COMPLETION: side_right : lib::Painted::side_right
    case lib::Painted::side_left:;
    }
  }
}

void static_binding() {
  static Item items[2];
  static auto &[my_weight, my_size] = items[1];
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):5 %s | xargs | FileCheck %s --check-prefix=STATIC_BINDING --match-full-lines
// STATIC_BINDING: COMPLETION: my_constant : macro COMPLETION: my_macro : my_macro(a, ...) COMPLETION: my_size : int my_size COMPLETION: my_weight : int my_weight
  my_size = 1;
  static lib::List<Pair> list;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):17 %s | xargs | FileCheck %s --check-prefix=STATIC --match-full-lines
// STATIC: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  list.begin()->second = 1;
}

void lambda_objects(Pair *pair) {
  auto deduced = [&] { return *pair; };
// RUN: lamvil++ -std=c++17 -fno-clang -code-completion-at=%s:%(line+2):13 %s | xargs | FileCheck %s --check-prefix=DEDUCED_RESULT --match-full-lines
// DEDUCED_RESULT: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  deduced().second = 1;
  auto with_init = [moved = pair] {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):12 %s | xargs | FileCheck %s --check-prefix=INIT_CAPTURE --match-full-lines
// INIT_CAPTURE: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
    moved->second = 1;
  };
}

void binding_in_lambda() {
  auto [my_weight, my_size] = Item();
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):28 %s | grep my_[sw] | xargs | FileCheck %s --check-prefix=BINDING_IN_LAMBDA --match-full-lines
// BINDING_IN_LAMBDA: COMPLETION: my_size : int my_size COMPLETION: my_weight : int my_weight
  auto sum = [&] { return my_weight + my_size; };
}

struct Unique {
  Unique(const Unique &) = delete;
  int owned;
};
void copy_of_unique(lib::List<Unique> &uniques) {
  auto copy = *uniques.begin();
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):8 %s | xargs | FileCheck %s --check-prefix=NO_COPY --match-full-lines
// NO_COPY: COMPLETION: Unique : struct COMPLETION: owned : int owned
  copy.owned = 1;
}

// Only what takes the arguments before the cursor, or everything if nothing does.
struct Chosen {
  int times;
};
void choose(int *from, int *to);
void choose(const Chosen &c, int times);
template <class T> void choose(T *from, T *to, int step);
template <class T> void choose(lib::List<T> &list, T value);
template <int N, class T> void choose(T value, T (&to)[N]);
void call_choose(Chosen chosen, int *numbers, lib::List<int> &list) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):19 %s | grep OVERLOAD | xargs | FileCheck %s --check-prefix=CHOOSE_POINTER --match-full-lines
// CHOOSE_POINTER: OVERLOAD: void choose(int *from, <int *to>) OVERLOAD: void choose(T *from, <T *to>, int step) OVERLOAD: void choose(T value, <T (&to)[N]>)
  choose(numbers, 0);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):16 %s | grep OVERLOAD | xargs | FileCheck %s --check-prefix=CHOOSE_LIST --match-full-lines
// CHOOSE_LIST: OVERLOAD: void choose(lib::List<T> &list, <T value>) OVERLOAD: void choose(T value, <T (&to)[N]>)
  choose(list, 0);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):20 %s | grep OVERLOAD | xargs | FileCheck %s --check-prefix=CHOOSE_EXPLICIT --match-full-lines
// CHOOSE_EXPLICIT: OVERLOAD: void choose(T value, <T (&to)[N]>)
  choose<3>(chosen, 0);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):32 %s | grep -c OVERLOAD | FileCheck %s --check-prefix=CHOOSE_ANY --match-full-lines
// CHOOSE_ANY: 3
  choose<Chosen, int, int>(chosen, 0);
}

template <class T> void pointers(T t) {
  auto *made = new Chosen(t);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):9 %s | xargs | FileCheck %s --check-prefix=NEW --match-full-lines
// NEW: COMPLETION: Chosen : struct COMPLETION: times : int times
  made->times = 1;
  auto address = &made[t];
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):12 %s | xargs | FileCheck %s --check-prefix=ADDRESS --match-full-lines
// ADDRESS: COMPLETION: Chosen : struct COMPLETION: times : int times
  address->times = 1;
}

// The virtual functions that a class can override, without those that it or a base closer to it has.
struct Shown {
  virtual ~Shown();
  virtual void show(int times, Item *item);
  virtual int measure() const = 0;
  virtual void visit(int *);
  virtual void visit(char *);
  virtual void finish() final;
  void stay();
};
struct Closer : Shown {
  void show(int n, Item *what) override;
};
template <class T> struct Taker {
  virtual void take(T value);
};
struct Overrider : Closer, Taker<Item> {
  void visit(char *other) override;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):11 %s | grep override | xargs | FileCheck %s --check-prefix=OVERRIDE --match-full-lines
// OVERRIDE: COMPLETION: measure : int measure() const override COMPLETION: show : void show(int n, Item *what) override COMPLETION: take : void take(Item) override COMPLETION: visit : void visit(int *) override
  virtual int number();
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):15 %s | FileCheck %s --check-prefix=BEHIND_EQUAL --implicit-check-not=override
// BEHIND_EQUAL: COMPLETION: Item : struct
  Item item = {};
};

// The enumerators of an enumeration that is expected, with their qualifier.
namespace colors {
enum class Hue { Mint };
struct Pen {
  Hue hue;
};
void mix(int amount, const Hue &hue);
} // namespace colors
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):50 %s | grep Mint | FileCheck %s --check-prefix=HUE_DEFAULT --match-full-lines
// HUE_DEFAULT: COMPLETION: Mint : colors::Hue::Mint
void paint(colors::Pen &pen, colors::Hue other = colors::Hue::Mint) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):13 %s | grep Mint | FileCheck %s --check-prefix=HUE_ASSIGN --match-full-lines
// HUE_ASSIGN: COMPLETION: Mint : colors::Hue::Mint
  pen.hue = other;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):21 %s | grep Mint | FileCheck %s --check-prefix=HUE_COMPARE --match-full-lines
// HUE_COMPARE: COMPLETION: Mint : colors::Hue::Mint
  while (pen.hue != other)
    ;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):22 %s | grep Mint | FileCheck %s --check-prefix=HUE_DIRECT --match-full-lines
// HUE_DIRECT: COMPLETION: Mint : colors::Hue::Mint
  colors::Hue direct(other), copy = other;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):26 %s | grep Mint | FileCheck %s --check-prefix=HUE_LIST --match-full-lines
// HUE_LIST: COMPLETION: Mint : colors::Hue::Mint
  colors::Pen list[] = {{other}};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):18 %s | grep Mint | FileCheck %s --check-prefix=HUE_ARGUMENT --match-full-lines
// HUE_ARGUMENT: COMPLETION: Mint : colors::Hue::Mint
  colors::mix(1, other);
}
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):33 %s | grep Mint | FileCheck %s --check-prefix=HUE_RETURN --match-full-lines
// HUE_RETURN: COMPLETION: Mint : colors::Hue::Mint
colors::Hue some_hue() { return colors::Hue::Mint; }

// In a template, an object whose class depends on T can have members that do not.
struct Wheel {
  int mass;
  Wheel *next(int count);
};
struct Couple {
  Wheel *left;
  int right;
};
template <class T> struct Machine {
  lib::List<Wheel> parts;
  Couple couple;
  Machine &self();
  void build(T t, Machine &other) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):26 %s | xargs | FileCheck %s --check-prefix=OWN_MEMBER --match-full-lines
// OWN_MEMBER: COMPLETION: Wheel : struct COMPLETION: mass : int mass COMPLETION: next : Wheel *next(int count)
    this->parts.begin()->mass = 1;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):31 %s | xargs | FileCheck %s --check-prefix=OTHER_MEMBER --match-full-lines
// OTHER_MEMBER: COMPLETION: Wheel : struct COMPLETION: mass : int mass COMPLETION: next : Wheel *next(int count)
    other.self().parts.at(t)->mass = 1;
    auto &first = *this->parts.begin();
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):11 %s | xargs | FileCheck %s --check-prefix=DEDUCED_MEMBER --match-full-lines
// DEDUCED_MEMBER: COMPLETION: Wheel : struct COMPLETION: mass : int mass COMPLETION: next : Wheel *next(int count)
    first.mass = 1;
    auto [left, right] = this->couple;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):11 %s | xargs | FileCheck %s --check-prefix=BOUND_MEMBER --match-full-lines
// BOUND_MEMBER: COMPLETION: Wheel : struct COMPLETION: mass : int mass COMPLETION: next : Wheel *next(int count)
    left->mass = 1;
    Machine *declared = this->parts.begin();
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):15 %s | xargs | FileCheck %s --check-prefix=DECLARED_MEMBER --match-full-lines
// DECLARED_MEMBER: COMPLETION: Machine : struct COMPLETION: build : void build(T t, Machine &other) COMPLETION: couple : Couple couple COMPLETION: parts : lib::List<Wheel> parts COMPLETION: self : Machine &self()
    declared->couple = {};
    auto loop = loop + t;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+1):10 %s | count 0
    loop.mass = 1;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):16 %s | grep OVERLOAD | FileCheck %s --check-prefix=MEMBER_CALL --match-full-lines
// MEMBER_CALL: OVERLOAD: Wheel *next(<int count>)
    first.next(1);
  }
};

// The number is a token of this declaration, and the type of the member one of another.
struct Ruler {
  Ruler(int width, int height, int depth);
  Ruler(const char *name, int width);
};
struct Drawer {
  Ruler ruler;
};
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):25 %s | grep OVERLOAD | xargs | FileCheck %s --check-prefix=MEMBER_LIST --match-full-lines
// MEMBER_LIST: OVERLOAD: Ruler{int width, <int height>, int depth}
Drawer drawer = {{1234, 5, 6}};

// What the constraints of a template parameter say of it.
template <class T, class U> concept Joined = requires(T *t, const U &u) {
  t->join(u, 1);
  u.width;
};
template <class> concept Unnamed = requires(Wheel w) { w.mass; };
template <class T> concept Chained = Unnamed<T> && Joined<int, T> && (Joined<T, int> || sizeof(T) > 1) && requires {
  typename T::link;
  T::create();
};
template <class T> requires Chained<T> void use_constraints(T t, Joined<int> auto *joined) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):5 %s | xargs | FileCheck %s --check-prefix=REQUIRES_CLAUSE --match-full-lines
// REQUIRES_CLAUSE: COMPLETION: join : join(u, 1) COMPLETION: width : width
  t.width = 1;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):11 %s | xargs | FileCheck %s --check-prefix=PLACEHOLDER --match-full-lines
// PLACEHOLDER: COMPLETION: join : join(u, 1)
  joined->join(1, 2);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):6 %s | xargs | FileCheck %s --check-prefix=DEMANDED_SCOPE --match-full-lines
// DEMANDED_SCOPE: COMPLETION: create : create() COMPLETION: link : link
  T::create();
}

// The parameters of a generic lambda most likely are the elements of the first argument in front of it.
template <class Range, class F> void for_all(Range &&range, F f);
template <class Iterator, class F> void for_all(Iterator first, Iterator last, F f);
void guess_elements(lib::List<Wheel> &wheels, Wheel *first, Wheel (&all)[2]) {
  for_all(wheels, [](const auto &wheel) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):11 %s | xargs | FileCheck %s --check-prefix=IN_RANGE --match-full-lines
// IN_RANGE: COMPLETION: Wheel : struct COMPLETION: mass : int mass COMPLETION: next : Wheel *next(int count)
    wheel.mass;
  });
  for_all(first, first + 2, [&](auto &a, auto &b) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):7 %s | xargs | FileCheck %s --check-prefix=BEHIND_ITERATOR --match-full-lines
// BEHIND_ITERATOR: COMPLETION: Wheel : struct COMPLETION: mass : int mass COMPLETION: next : Wheel *next(int count)
    b.mass = 1;
  });
  for_all(all, [](auto wheel) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):20 %s | xargs | FileCheck %s --check-prefix=IN_ARRAY --match-full-lines
// IN_ARRAY: COMPLETION: Wheel : struct COMPLETION: mass : int mass COMPLETION: next : Wheel *next(int count)
    wheel.next(1)->mass = 1;
  });
}

// The constructors of a class without a name.
struct {
  Item item;
} unnamed;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):31 %s | grep OVERLOAD | FileCheck %s --check-prefix=UNNAMED --match-full-lines
// UNNAMED: OVERLOAD: ()
auto copy = decltype(unnamed)(unnamed);

// Groups that are left out.
void left_out(Pair pair) {
#if 1
  int local_group;
#elif 0
#if 0
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):14 %s | xargs | FileCheck %s --check-prefix=LEFT_OUT --match-full-lines
// LEFT_OUT: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
  pair.first.size = 1;
#endif
#else
  int other_group;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):16 %s | grep _group | xargs | FileCheck %s --check-prefix=ELSE --match-full-lines
// ELSE: COMPLETION: local_group : int local_group COMPLETION: other_group : int other_group
  pair.first = other_group;
#endif
}

// An error on the line above.
#ifdef ERRORS
void broken_heads(Pair pair, int i, lib::List<Item> &items) {
  for (Item &item : items.nothing(1 2)) {
// RUN: lamvil++ -DERRORS -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):10 %s | xargs | FileCheck %s --check-prefix=ERROR_IN_RANGE --match-full-lines
// ERROR_IN_RANGE: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
    item.size = 0;
  }
  if (pair.(1) ||
// RUN: lamvil++ -DERRORS -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):15 %s | xargs | FileCheck %s --check-prefix=ERROR_IN_CONDITION --match-full-lines
// ERROR_IN_CONDITION: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
      || pair.first.size)
    i = 1;
  if (pair.second == i {
    i = 2;
// RUN: lamvil++ -DERRORS -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):19 %s | xargs | FileCheck %s --check-prefix=ELSE_IF --match-full-lines
// ELSE_IF: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  } else if (pair.second) {
  }
}
int broken_lines(Pair pair, int i) {
  Item item = ;
// RUN: lamvil++ -DERRORS -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):8 %s | xargs | FileCheck %s --check-prefix=ERROR_IN_INITIALIZER --match-full-lines
// ERROR_IN_INITIALIZER: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
  item.size = 0;
  i = (1 + pair.second
// RUN: lamvil++ -DERRORS -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):8 %s | xargs | FileCheck %s --check-prefix=NO_PARENTHESIS --match-full-lines
// NO_PARENTHESIS: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  pair.first.size = 1;
  int count = pair.second
// RUN: lamvil++ -DERRORS -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):8 %s | xargs | FileCheck %s --check-prefix=NO_SEMICOLON --match-full-lines
// NO_SEMICOLON: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  pair.first.size = 1;
  takes_list(1, "x
// RUN: lamvil++ -DERRORS -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):8 %s | xargs | FileCheck %s --check-prefix=NO_QUOTE --match-full-lines
// NO_QUOTE: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  pair.first.size = 1;
  int list[] = {1, 2
// RUN: lamvil++ -DERRORS -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):8 %s | xargs | FileCheck %s --check-prefix=NO_BRACE --match-full-lines
// NO_BRACE: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  pair.first.size = 1;
}
#endif

// Parameters in their list, and in a requires-expression.
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):51 %s | grep my_ | xargs | FileCheck %s --check-prefix=PARAMETERS --match-full-lines
// PARAMETERS: COMPLETION: my_constant : macro COMPLETION: my_macro : my_macro(a, ...) COMPLETION: my_parameter : int my_parameter
void with_parameter(int my_parameter, decltype(my_parameter) b);
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):67 %s | grep my_ | xargs | FileCheck %s --check-prefix=CONSTRAINT --match-full-lines
// CONSTRAINT: COMPLETION: my_constant : macro COMPLETION: my_macro : my_macro(a, ...) COMPLETION: my_parameter : T my_parameter
template <class T> concept Measured = requires(T my_parameter) { { my_parameter.size }; };

// Parentheses that are not closed.
#ifdef CONDITION
void unfinished() {
// RUN: lamvil++ -DCONDITION -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):23 %s | xargs | FileCheck %s --check-prefix=UNFINISHED --match-full-lines
// UNFINISHED: COMPLETION: Pair : struct COMPLETION: first : Item first COMPLETION: second : int second
  if (Pair pair; pair.
}
#else
void unfinished_call(Pair pair) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):21 %s | xargs | FileCheck %s --check-prefix=CALL --match-full-lines
// CALL: COMPLETION: Item : struct COMPLETION: size : int size COMPLETION: weight : int weight
  ID(ID(pair).first.
#endif
