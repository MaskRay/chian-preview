// Completion in C; see SemaCXX/completion.cpp.
struct Item {
  int weight, size;
  struct {
    int inner;
  };
};
enum Color { red, green };
typedef struct Item *ItemPtr;

int member(ItemPtr item, struct Item items[]) {
  // RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):11 %s | xargs | FileCheck %s --check-prefix=ARROW --match-full-lines
  // ARROW: COMPLETION: inner : int inner COMPLETION: size : int size COMPLETION: weight : int weight
  (item)->size = 1;
  // RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):21 %s | xargs | FileCheck %s --check-prefix=ELEMENT --match-full-lines
  // ELEMENT: COMPLETION: inner : int inner COMPLETION: size : int size COMPLETION: weight : int weight
  return items[red].size;
}
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):40 %s | xargs | FileCheck %s --check-prefix=LIST --match-full-lines
// LIST: COMPLETION: size : int size OVERLOAD: Item{int weight, <int size>, {}}
struct Item list[] = {{.weight = 1, .size = 2}};
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):11 %s | FileCheck %s --check-prefix=NAME --match-full-lines
// NAME: COMPLETION: green : enumerator
int i = gr;
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):8 %s | xargs | FileCheck %s --check-prefix=TAG --match-full-lines
// TAG: COMPLETION: Color : enum COMPLETION: Item : struct
struct Item item;

// RUN: not lamvil -fno-clang -code-completion-at=%s:900:1 %s 2>&1 | FileCheck %s --check-prefix=NOWHERE
// NOWHERE: no place '{{.*}}:900:1' in

// Behind several designators.
struct Shelf {
  struct Item items[2];
  enum Color colors[2];
};
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):35 %s | xargs | FileCheck %s --check-prefix=DESIGNATORS --match-full-lines
// DESIGNATORS: COMPLETION: size : int size OVERLOAD: Shelf{<struct Item items[2]>, enum Color colors[2]}
struct Shelf shelf = {.items[1].size = 1};
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):36 %s | grep enumerator | xargs | FileCheck %s --check-prefix=DESIGNATED_VALUE --match-full-lines
// DESIGNATED_VALUE: COMPLETION: green : enumerator COMPLETION: red : enumerator
struct Shelf other = {.colors[1] = green};

// In directives: the macros that are defined up to there.
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+3):15 %s | grep _LIMIT | xargs | FileCheck %s --check-prefix=IF --match-full-lines
// IF: COMPLETION: LOW_LIMIT : macro
#define LOW_LIMIT 1
#if defined(LOW)
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):10 %s | grep _LIMIT | xargs | FileCheck %s --check-prefix=ELIF --match-full-lines
// ELIF: COMPLETION: LOW_LIMIT : macro
#elif LOW
#endif
#if 0
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):11 %s | grep _LIMIT | xargs | FileCheck %s --check-prefix=IN_GROUP --match-full-lines
// IN_GROUP: COMPLETION: LOW_LIMIT : macro
#ifdef LOW
#endif
#endif
#define HIGH_LIMIT 2
