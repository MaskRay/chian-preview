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
  // ARROW: COMPLETION: inner COMPLETION: size COMPLETION: weight
  (item)->size = 1;
  // RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):21 %s | xargs | FileCheck %s --check-prefix=ELEMENT --match-full-lines
  // ELEMENT: COMPLETION: inner COMPLETION: size COMPLETION: weight
  return items[red].size;
}
// RUN: lamvil -fno-clang -code-completion-at=%s:%(line+2):11 %s | FileCheck %s --check-prefix=NAME --match-full-lines
// NAME: COMPLETION: green
int i = gr;

// RUN: not lamvil -fno-clang -code-completion-at=%s:900:1 %s 2>&1 | FileCheck %s --check-prefix=NOWHERE
// NOWHERE: no place '{{.*}}:900:1' in
