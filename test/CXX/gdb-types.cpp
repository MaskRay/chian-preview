// gdb shows types and values as with clang. Its versions print short enumerations and template arguments differently.
// At -O2 a value may be lost, but not wrong.
// REQUIRES: gdb
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: lamvil++ -std=c++17 -fno-clang -g -O0 a.cpp -o O0 && %gdb -x commands O0 | FileCheck %s --check-prefixes=CHECK,O0
// RUN: lamvil++ -std=c++17 -fno-clang -g -O2 a.cpp -o O2 && %gdb -x commands O2 | FileCheck %s --check-prefixes=CHECK,O2

// CHECK:      inspect (shape=..., array=..., tuple=..., variant=...,
// O0-SAME:      callback={{.*}}<areaOf(shapes::Shape const&, int)>, member=&Node::key, flags=(shapes::Filled | shapes::Dashed))
// CHECK:      $1 = (shapes::Shape &) {{.*}} <vtable for shapes::Box+16>, color = shapes::Color::Green
// CHECK-NEXT: $2 = {<shapes::Shape> = {{{.*}}}, <shapes::Named> = {name = {{.*}} "box", static count = 2}, width = 3, height = 4, depth = 5, is_open = 1
// CHECK-NEXT: $3 = (shapes::Box *) 0x

// CHECK-NEXT: type = struct shapes::Box : public shapes::Shape, public shapes::Named {
// CHECK-NEXT:   int width;
// CHECK-NEXT:   int height;
// CHECK-NEXT:   unsigned int depth : 3;
// CHECK-NEXT:   unsigned int is_open : 1;
// CHECK:        Box(int, int);
// CHECK-NEXT:   virtual int area(void) const;
// CHECK-NEXT: }
// CHECK-NEXT: type = enum class shapes::Color : unsigned char {
// CHECK:        shapes::Color::Red
// CHECK:        shapes::Color::Green = 5
// CHECK:      $4 = 2

// CHECK-NEXT: $5 = (Array<short, 3> &) {{.*}}: {items = {7, 8, 9}}
// CHECK-NEXT: type = struct Array<short, 3> [with T = short{{.*}}] {
// CHECK-NEXT:   T items[3];
// CHECK:      type = Tuple<int, char> &
// CHECK-NEXT: $6 = (Tuple<int, char> &) {{.*}}: {<Tuple<char>> = {<Tuple<>> = {<No data fields>}, value = 99 'c'}, value = 6}
// CHECK-NEXT: $7 = (Variant &) {{.*}}: {{\{\{}}number = 1069547520, real = 1.5}, is_real = true}

// CHECK-NEXT: $8 = {key = 20, next = 0x0}
// CHECK-NEXT: type = struct Node {
// CHECK-NEXT:   int key;
// CHECK-NEXT:   Node *next;
// CHECK-NEXT: } *
// CHECK-NEXT: type = Callback
// CHECK-NEXT: type = class {...}
// O0-NEXT:    $9 = 1069547578
// O2-NEXT:    $9 = {{1069547578$|<optimized out>}}
// CHECK-NEXT: $10 = 12

//--- commands
break stop
run
up
print shape
print *(shapes::Box *)&shape
set print object on
print &shape
ptype shapes::Box
ptype shapes::Color
print shapes::Named::count
print array
ptype array
whatis tuple
print tuple
print variant
print *list->next
ptype list
whatis callback
whatis add
print result
print shape.area()

//--- a.cpp
namespace shapes {
enum class Color : unsigned char { Red, Green = 5 };
enum Flags { None = 0, Filled = 1, Dashed = 2 };

struct Shape {
  Color color = Color::Green;
  virtual ~Shape() {}
  virtual int area() const = 0;
};
struct Named {
  const char *name;
  static int count;
};
int Named::count = 2;
struct Box : Shape, Named {
  int width, height;
  unsigned depth : 3, is_open : 1;
  Box(int w, int h) : Named{"box"}, width(w), height(h), depth(5), is_open(1) {}
  int area() const override { return width * height; }
};
} // namespace shapes

template <class T, int N> struct Array {
  T items[N];
  T &operator[](int i) { return items[i]; }
};
template <class... Ts> struct Tuple {};
template <class T, class... Ts> struct Tuple<T, Ts...> : Tuple<Ts...> {
  T value;
};

struct Variant {
  union {
    int number;
    float real;
  };
  bool is_real;
};

struct Node {
  int key;
  Node *next;
};

using Callback = int (*)(const shapes::Shape &, int);

int areaOf(const shapes::Shape &s, int factor) { return s.area() * factor; }

__attribute__((noinline)) void stop() { asm volatile("" ::: "memory"); }

__attribute__((noinline)) int inspect(shapes::Shape &shape, Array<short, 3> &array, Tuple<int, char> &tuple,
                                      Variant &variant, Node *list, Callback callback, int Node::*member,
                                      shapes::Flags flags) {
  auto add = [&shape, flags](int n) { return shape.area() + flags + n; };
  int result = callback(shape, 2) + array[1] + tuple.value + variant.number + list->next->*member;
  stop();
  return result + add(1);
}

int main() {
  shapes::Box box(3, 4);
  Array<short, 3> array = {{7, 8, 9}};
  Tuple<int, char> tuple;
  tuple.value = 6;
  static_cast<Tuple<char> &>(tuple).value = 'c';
  Variant variant;
  variant.real = 1.5f, variant.is_real = true;
  Node second = {20, nullptr}, first = {10, &second};
  return inspect(box, array, tuple, variant, &first, areaOf, &Node::key,
                 shapes::Flags(shapes::Filled | shapes::Dashed)) == 0;
}
