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
};
template <class T> struct Pointer {
  T *operator->();
  T &operator*();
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
// MEMBER: COMPLETION: Base COMPLETION: Box COMPLETION: get COMPLETION: in_base COMPLETION: value
  box.value = {};
}

void prefix(lib::Box<Item> box) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):10 %s | xargs | FileCheck %s --check-prefix=PREFIX --match-full-lines
// PREFIX: COMPLETION: in_base
  box.in_base = 1;
}

void arrow(lib::Pointer<Item> p) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):6 %s | xargs | FileCheck %s --check-prefix=ARROW --match-full-lines
// ARROW: COMPLETION: Item COMPLETION: size COMPLETION: weight
  p->size = 1;
}

void loop(lib::List<Pair> list) {
  for (auto &e : list)
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):7 %s | xargs | FileCheck %s --check-prefix=LOOP --match-full-lines
// LOOP: COMPLETION: Pair COMPLETION: first COMPLETION: second
    e.second = 1;
}

void array(Pair (&list)[3]) {
  for (auto &e : list)
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):7 %s | xargs | FileCheck %s --check-prefix=ARRAY --match-full-lines
// ARRAY: COMPLETION: Pair COMPLETION: first COMPLETION: second
    e.second = 1;
}

void binding(lib::List<Pair> list) {
  for (auto &[item, n] : list)
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):10 %s | xargs | FileCheck %s --check-prefix=BINDING --match-full-lines
// BINDING: COMPLETION: Item COMPLETION: size COMPLETION: weight
    item.size = 1;
}

template <class T> void dependent(lib::Box<T> box) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):7 %s | xargs | FileCheck %s --check-prefix=DEPENDENT --match-full-lines
// DEPENDENT: COMPLETION: Base COMPLETION: Box COMPLETION: get COMPLETION: in_base COMPLETION: value
  box.value = T();
}

template <class T> struct Parent {
  T from_parent;
};
template <class T> struct Derived : Parent<T> {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):20 %s | xargs | FileCheck %s --check-prefix=THIS --match-full-lines
// THIS: COMPLETION: Derived COMPLETION: Parent COMPLETION: f COMPLETION: from_parent COMPLETION: late
  void f() { this->from_parent = 1; }
  T late;
};

// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):14 %s | xargs | FileCheck %s --check-prefix=NAMESPACE --match-full-lines
// NAMESPACE: COMPLETION: Base COMPLETION: Box COMPLETION: Color COMPLETION: List COMPLETION: Pointer COMPLETION: alpha COMPLETION: delta COMPLETION: v1
int i = lib::alpha;

// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):24 %s | xargs | FileCheck %s --check-prefix=ENUM --match-full-lines
// ENUM: COMPLETION: Green COMPLETION: Red
auto red = lib::Color::Red;

void macro(Pair pair) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):19 %s | xargs | FileCheck %s --check-prefix=MACRO --match-full-lines
// MACRO: COMPLETION: Pair COMPLETION: first COMPLETION: second
  int i = ID(pair.second);
}

int name(int parameter) {
  struct local_class {};
  int local_variable = parameter;
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):13 %s | xargs | FileCheck %s --check-prefix=NAME --match-full-lines
// NAME: COMPLETION: local_class COMPLETION: local_variable
  return local;
  int local_later;
}

// A macro that drops its argument, as assert() can.
#define DROP(x)
void dropped(Pair pair) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):13 %s | xargs | FileCheck %s --check-prefix=DROPPED --match-full-lines
// DROPPED: COMPLETION: Pair COMPLETION: first COMPLETION: second
  DROP(pair.second);
}

// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):45 %s | xargs | FileCheck %s --check-prefix=OFFSETOF --match-full-lines
// OFFSETOF: COMPLETION: Item COMPLETION: size COMPLETION: weight
int offset = __builtin_offsetof(Pair, first.size);

void of_lambda() {
  auto local = [] { return Item(); };
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):11 %s | xargs | FileCheck %s --check-prefix=LAMBDA --match-full-lines
// LAMBDA: COMPLETION: Item COMPLETION: size COMPLETION: weight
  local().size;
}

// The end of an initializer is missing.
#ifdef INITIALIZER
struct Owner {
  Item item;
  Owner(Pair pair);
};
// RUN: lamvil++ -DINITIALIZER -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):37 %s | xargs | FileCheck %s --check-prefix=INITIALIZER --match-full-lines
// INITIALIZER: COMPLETION: Pair COMPLETION: first COMPLETION: second
Owner::Owner(Pair pair) : item(pair. {}
#endif

// Parentheses that are not closed.
#ifdef CONDITION
void unfinished() {
// RUN: lamvil++ -DCONDITION -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):23 %s | xargs | FileCheck %s --check-prefix=UNFINISHED --match-full-lines
// UNFINISHED: COMPLETION: Pair COMPLETION: first COMPLETION: second
  if (Pair pair; pair.
}
#else
void unfinished_call(Pair pair) {
// RUN: lamvil++ -std=c++20 -fno-clang -code-completion-at=%s:%(line+2):21 %s | xargs | FileCheck %s --check-prefix=CALL --match-full-lines
// CALL: COMPLETION: Item COMPLETION: size COMPLETION: weight
  ID(ID(pair).first.
#endif
