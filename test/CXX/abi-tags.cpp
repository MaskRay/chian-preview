// The tags of a type are part of the names of what returns it or has it as type.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#define TAG(...) __attribute__((abi_tag(__VA_ARGS__)))

namespace lib {
inline namespace v2 TAG("v2") {
struct Text {
  const char *s;
  Text(const char *s) : s(s) {}
  Text(const Text &x) : s(x.s) {}
  ~Text() {}
  Text upper() const { return "UPPER"; }
};
Text shared = "shared";
} // namespace v2 TAG("v2")
template <class T, class U> struct Pair {
  T first;
  U second;
};
struct TAG("two", "one") Tagged {
  int value;
  Tagged(int v) : value(v) {}
  ~Tagged() {}
  int get() { return value; }
  TAG("own") int own() { return value + 1; }
};
template <class T> struct TAG("box") Box {
  T value;
  T get() { return value; }
  static T zero;
};
template <class T> T Box<T>::zero = 0;
} // namespace lib
using lib::Text;

Text plain = "plain", *pointer = &plain, array[2] = {"a0", "a1"};
static Text internal = "internal";
const Text &reference = plain;
lib::Box<int> box = {5};
lib::Tagged tagged = 6;
int number = 7;
TAG("var") int variable = 8;

Text make() {
  static Text cached = "cached";
  return cached;
}
Text both(Text t) { return t; }
lib::Pair<int, Text> pair(int n) { return {n, "pair"}; }
lib::Pair<int, Text> twice(lib::Pair<int, Text> p) { return p; }
lib::Tagged tag(int n) { return n; }
lib::Box<int> boxed() { return {9}; }
int unbox(lib::Box<int> b) { return b.get(); }
TAG("f2", "f1") int function() { return 10; }
TAG("mine") Text marked() { return "marked"; }
template <class T> Text show(T t) { return t; }
template <class T> T same(T t) { return t; }
template <class T> Text value = "value";

struct Members {
  Text text() const { return "text"; }
  operator Text() { return "converted"; }
  Text operator+(int) { return "sum"; }
  static Text shared;
};
Text Members::shared = "member";

struct Both {
  Text text;
  int n;
};
auto [part, count] = Both{"part", 11};
auto lambda = [](int) { return Text("lambda"); };

Text local() {
  struct Local {
    Text text() { return "local"; }
    int number() { return 12; }
  } x;
  auto f = [](const Text &t) -> const Text & { return t; };
  printf("%d %s\n", x.number(), f("in").s);
  return x.text();
}
// The tag of a name around the lambda is not one of the result.
template <class T> void visit(T t) {
  auto f = [](Text &t) -> Text & { return t; };
  t(f(plain));
}

int main() {
  printf("%s %s %s %s %s\n", make().s, both("both").s, pair(1).second.s, twice(pair(2)).second.s, marked().s);
  printf("%s %s %s\n", show("show").s, same(plain).s, value<int>.s);
  printf("%s %s %s %s\n", Members().text().s, Text(Members()).s, (Members() + 1).s, Members::shared.s);
  printf("%s %d %s %s %s\n", part.s, count, lambda(0).s, local().s, lib::shared.upper().s);
  printf("%d %d %d %d %d\n", tag(1).get(), tag(1).own(), unbox(boxed()), function(), lib::Box<int>::zero);
  printf("%s %s %s %s %d %d %d\n", pointer->s, array[1].s, internal.s, reference.s, box.value, tagged.value, variable);
  visit([](Text &t) { printf("%s %d\n", t.s, number); });
}
