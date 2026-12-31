// The code and the data are the same with and without -g. -s removes the debug sections and the symbol table.
// RUN: lamvil++ -fno-clang -O0 -Wl,-s %s -o %t.O0 && lamvil++ -fno-clang -O0 -g -Wl,-s %s -o %t.O0g && cmp %t.O0 %t.O0g
// RUN: lamvil++ -fno-clang -O1 -Wl,-s %s -o %t.O1 && lamvil++ -fno-clang -O1 -g -Wl,-s %s -o %t.O1g && cmp %t.O1 %t.O1g
// RUN: lamvil++ -fno-clang -O2 -Wl,-s %s -o %t.O2 && lamvil++ -fno-clang -O2 -g -Wl,-s %s -o %t.O2g && cmp %t.O2 %t.O2g
#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

struct Shape {
  virtual ~Shape() = default;
  virtual double area() const = 0;
};
struct Square : Shape {
  double side;
  explicit Square(double side) : side(side) {}
  double area() const override { return side * side; }
};
struct Circle : Shape {
  double radius;
  explicit Circle(double radius) : radius(radius) {}
  double area() const override {
    const double pi = 3.14159;
    return pi * radius * radius;
  }
};

template <class T, class... Rest> struct Longest {
  using Next = Longest<Rest...>;
  static constexpr unsigned value = sizeof(T) > Next::value ? sizeof(T) : Next::value;
};
template <class T> struct Longest<T> {
  static constexpr unsigned value = sizeof(T);
};

// Debug records of values that are folded, unused, split by SROA, changed in a loop, or not available everywhere.
static int walk(const std::vector<int> &v, int limit, int unused) {
  struct {
    int sum, count;
  } state = {0, 0};
  const char *name = "walk";
  for (unsigned i = 0, e = v.size(); i != e; ++i) {
    int x = v[i], twice = x * 2, unread = twice + 1;
    if (x > limit)
      throw std::out_of_range(name);
    state.sum += [&, twice] { return twice + limit; }();
    ++state.count;
  }
  return state.sum / (state.count ? state.count : 1);
}

static long steps(long n) {
  long result = 0;
  switch (n % 4) {
  case 0: {
    long half = n / 2;
    result = half;
    break;
  }
  case 1:
    result = n * 3 + 1;
    break;
  default:
    result = n - 1;
  }
  asm volatile("" : "+r"(result));
  return n > 1 ? result + steps(n / 2) : result;
}

int main(int argc, char **argv) {
  std::map<std::string, int> counts;
  for (int i = 0; i < argc; ++i)
    ++counts[argv[i]];
  Shape *shapes[] = {new Square(argc), new Circle(argc)};
  double total = 0;
  for (Shape *s : shapes) {
    total += s->area();
    delete s;
  }
  try {
    total += walk({1, 2, 3}, argc, 7);
  } catch (const std::exception &e) {
    std::printf("%s %zu\n", e.what(), counts.size());
  }
  static int calls;
  return int(total) + int(steps(argc)) + ++calls + Longest<char, long, int>::value;
}
