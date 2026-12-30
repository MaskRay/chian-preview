// RUN: env CXXFLAGS=-std=c++20 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t output
// Pointers to virtual functions of classes that nothing else completes.
extern "C" int printf(const char *, ...);
template <class T> struct Base {
  virtual int e() { return 9; }
  virtual int f(T *) = 0;
};
struct Derived : Base<int> {
  int f(int *) { return 2; }
};
int call(Base<int> *b) {
  int (Base<int>::*m)(int *) = &Base<int>::f;
  return m ? (b->*m)(0) : -1;
}

// Only the base says that it is virtual.
struct Root {
  virtual int e() { return 7; }
  virtual int f() { return 8; }
};
template <class T> struct Override : Root {
  int f() { return sizeof(T); }
};
struct Last : Override<char> {
  int f() { return 5; }
};
int callOverride(Override<char> *p, int (Override<char>::*m)() = &Override<char>::f) { return m ? (p->*m)() : -1; }

// A member of the class needs the pointer.
template <class T> struct Self {
  virtual int e() { return 1; }
  virtual int f() { return 3; }
  template <int (Self::*M)()> struct Tag {
    static int get(Self *p) { return M ? (p->*M)() : -1; }
  };
  typedef Tag<&Self::f> tag;
  static constexpr int (Self::*constant)() = &Self::f;
};
int callTag(Self<int> *p) { return Self<int>::tag::get(p); }
bool isNull() { return Self<char>::constant == nullptr; }

template <class T> bool isNullInside(T *) {
  typedef Base<T> B;
  int (B::*m)(T *) = &B::f;
  return m == nullptr;
}

int main() {
  Derived d;
  Last l;
  Self<int> s;
  long i;
  printf("%d %d %d %d %d\n", call(&d), callOverride(&l), callTag(&s), isNull(), isNullInside(&i));
}
