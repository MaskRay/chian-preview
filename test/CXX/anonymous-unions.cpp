// The initializers of anonymous unions in blocks, also of static ones, and of the structs in them.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
int next() {
  static union {
    int n = 5;
  };
  return n++;
}
inline int grow() {
  static union {
    int n = next();
    char c;
  };
  {
    static union {
      int n;
    };
    n += 10;
  }
  return ++n;
}
template <class T> int size(T *) { return sizeof(T); }
template <class T> int instance() {
  union {
    T t = sizeof(T);
    char c;
  };
  union {
    int s = size(this);
    char d[9];
  };
  return t * 100 + s;
}
struct S {
  union {
    struct {
      int a = 1, b = 2;
    };
    long c;
  };
};
inline int structs() {
  union {
    long c;
    struct {
      int a = 3, b;
    };
  };
  S s;
  return a * 100 + s.a * 10 + s.b;
}
int main() {
  printf("%d %d\n", next(), structs());
  for (int i = 0; i != 2; ++i)
    printf("%d ", grow());
  printf("%d %d\n", instance<int>(), instance<short>());
}
