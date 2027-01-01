// What a class finds in its bases, and which object the initializer of a member sees.
// RUN: lamvil++ -fno-clang -std=c++17 %s -o %t && %t | FileCheck %s
extern "C" int printf(const char *, ...);

template <class D, class R> struct Visitor {
  R visit(int *p) { return R(*p); }
  R visit(int &i) { return R(i + 1); }
  void other(int &) {}
  template <class It> void visit(It, It) {}
};

// The using-declaration is behind the function that needs it.
struct Rewriter : Visitor<Rewriter, long> {
  using Base = Visitor<Rewriter, long>;
  long first(int *p) { return visit(p); }
  long visit(const char *p) { return first(nullptr == p ? &value : &value) + visit(value); }
  int value = 20;
  using Base::visit;
};

// The base of a local class is known only with the function.
static int local(int *q) {
  struct Local : Visitor<Local, int> {
    int visit(int *p) { return Visitor::visit(p) + 1; }
  };
  return Local().visit(q);
}

// The name of a base of an instance is that of the instance.
template <class D> struct Facade {
  typedef D value;
};
template <class D, class W> struct Adaptor : Facade<D> {
  using Base = typename Adaptor::Facade;
  W wrapped;
};
struct Iterator : Adaptor<Iterator, int *> {
  typedef Adaptor::Facade::value value;
};

struct Tree {
  enum class Kind { Insert, Delete };
  template <class T> struct Of {
    using KindOf = Kind;
  };
  using Mine = Of<int>;
};
static constexpr int number = int(Tree::Mine::KindOf::Delete);

struct Inner {
  int a = 3;
  int *p = &a;
  int b = a + 1;
  int c = this->a + 2;
};
struct Outer {
  int a = 70;
  Inner i = {5};
  int f() {
    Inner own{6};
    return *own.p * 100 + own.b * 10 + own.c;
  }
};

// The class in front of a name chooses one of two bases, also in a temporary.
struct A {
  int v;
  constexpr int m() const { return v; }
};
struct B : A {};
struct TwoBases : A, B {};
static_assert(TwoBases{{1}, {{2}}}.B::m() == 2 && TwoBases{{1}, {{2}}}.B::v == 2, "");
TwoBases make(int a, int b) { return {{a}, {{b}}}; }

int main() {
  int i = 7;
  // CHECK: 41 8
  printf("%ld %d\n", Rewriter().visit("x"), local(&i));
  // CHECK-NEXT: 1 1
  printf("%d %d\n", int(sizeof(Iterator::value) == sizeof(Iterator)), number);
  Outer o;
  // CHECK-NEXT: 5 6 7 678
  printf("%d %d %d %d\n", *o.i.p, o.i.b, o.i.c, o.f());
  const int &r = make(5, 6).B::v;
  // CHECK-NEXT: 2 4 6
  printf("%d %d %d\n", make(1, 2).B::m(), make(3, 4).B::v, r);
}
