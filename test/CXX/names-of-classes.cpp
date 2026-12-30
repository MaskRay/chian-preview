// Of most instances only the names are used; these have to be right before the class has a layout.
// RUN: lamvil++ -fno-clang %s -o %t && %t | FileCheck %s
extern "C" int printf(const char *, ...);
template <class T> class Hidden {
  typedef int type;
  template <class U> friend struct Friend;
};
template <class T> struct Shown : private Hidden<T> {
  typedef long type;
};
template <class T, class = void> struct SizeOfType {
  static constexpr int value = 0;
};
template <class T> struct SizeOfType<T, decltype(void(sizeof(typename T::type)))> {
  static constexpr int value = sizeof(typename T::type);
};
template <class T> struct Friend {
  static constexpr int value = sizeof(typename Hidden<T>::type);
};

// Each names the next one, which nothing has to lay out until it is used.
template <class T> struct Traits {
  using next = Traits<T *>;
  static int count() { return 5; }
  T member;
};

// The first use is a name, the next one needs everything.
template <class T> struct Base {
  using type = T;
  virtual int get() { return 1; }
  T value = 3;
};
template <class T> struct Derived : Base<T> {
  using Base<T>::value;
  int get() { return 2 + value; }
  Derived &operator=(const Derived &) = default;
};
template <class T> struct Assigned : Derived<T> {
  using Derived<T>::operator=;
};
typename Derived<char>::type c = 'c';

template <class T> struct Instance {
  using type = T;
  static T counter;
  static T next() { return ++counter; }
};
template <class T> T Instance<T>::counter = 7;
Instance<int>::type i = 1;
template struct Instance<int>;

int main() {
  // CHECK: 0 8 4
  printf("%d %d %d\n", SizeOfType<Hidden<int>>::value, SizeOfType<Shown<int>>::value, Friend<int>::value);
  using P = typename Traits<int>::next;
  // CHECK: 8
  printf("%d\n", int(sizeof(P)));
  Derived<char> d, e;
  Base<char> &b = d;
  e.value = 9;
  d = e;
  Assigned<char> a;
  a = e;
  // CHECK: 11 11 16 c 8
  printf("%d %d %d %c %d\n", b.get(), a.get(), int(sizeof(d)), c, Instance<int>::next());
}
