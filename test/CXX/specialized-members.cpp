// Explicit specializations of members of an instance that is used before them, and of functions with default arguments.
// Partial specializations that are declared before their definition.
// RUN: lamvil++ -fno-clang -std=c++17 %s -o %t && %t | FileCheck %s
extern "C" int printf(const char *, ...);

template <class T> struct List {
  static int shared;
  int k;
  List();
  ~List();
  void insert(T &);
  static int twice(int a, int b = sizeof(T));
};
struct Before {
  List<int> list;
};

// The generic definitions are not those of the specializations.
template <class T> int List<T>::shared = 1;
template <class T> List<T>::List() : k(1) {}
template <class T> List<T>::~List() { printf("generic\n"); }
template <class T> void List<T>::insert(T &) {}
template <class T> int List<T>::twice(int, int) { return 0; }
template <> int List<int>::shared = 5;
template <> List<int>::List() : k(7) {}
template <> List<int>::~List() { printf("special\n"); }
template <> void List<int>::insert(int &x) { x = ++k; }
template <> int List<int>::twice(int x, int y) { return x * y; }

template <class T> int function(T, int b = sizeof(T), long c = 7) { return 0; }
template <> int function(int, int, long);
template <> int function(int a, int b, long c) { return a * 100 + b * 10 + c; }
template <class T> struct Object {
  int k;
  Object(int k = sizeof(T));
};
template <> Object<long>::Object(int a) : k(a) {}

// Members of a member class that is specialized are not in a template.
template <class T> struct Proxy {
  class Result {
    int k;
  };
};
using CharProxy = Proxy<char>;
template <> struct CharProxy::Result {
  static int count;
  bool isValid(int);
};
int CharProxy::Result::count = 3;
bool CharProxy::Result::isValid(int k) { return k == count; }

template <class T, int N> struct Engine;
template <class T> struct Engine<T *, 2>;
Engine<int *, 2> *engine;
template <class T> struct Engine<T *, 2> {
  typedef T Element;
  Engine<T *, 2> *next;
  Element read(const T &) const;
  template <class U> static U other(U);
};
template <class T> T Engine<T *, 2>::read(const T &t) const { return t + 1; }
template <class T> template <class U> U Engine<T *, 2>::other(U u) { return u + sizeof(T); }

int main() {
  // CHECK: 5 7 8 8
  // CHECK-NEXT: 147 8 1
  // CHECK-NEXT: 6 5
  // CHECK-NEXT: special
  Before b;
  int x = 0;
  b.list.insert(x);
  printf("%d %d %d %d\n", List<int>::shared, b.list.k - 1, x, List<int>::twice(2));
  printf("%d %d %d\n", function(1), Object<long>().k, CharProxy::Result().isValid(3));
  Engine<int *, 2> e{};
  printf("%d %d\n", e.read(5), engine->other(1));
}
// The const overload does not fit get<0>() before the last specialization of Element.
template <int, class> struct Element;
struct Tuple {
  int a = 3;
  template <int I> typename Element<I, Tuple>::type &get();
  template <int I> typename Element<I, const Tuple>::type &get() const;
};
template <> struct Element<0, Tuple> {
  using type = int;
};
template <> Element<0, Tuple>::type &Tuple::get<0>() { return a; }
template <> struct Element<0, const Tuple> {
  using type = const int;
};
template <> Element<0, const Tuple>::type &Tuple::get<0>() const { return a; }
