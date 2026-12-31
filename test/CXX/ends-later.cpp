// A class that ends behind a body is incomplete in it, however late the body is read and analyzed.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: %S/Inputs/compare.sh main.cpp ./out output
// RUN: env LAMVILFLAGS=-fskip-unused-declarations %S/Inputs/compare.sh main.cpp ./out output
// The first compilation checks the header, the others know it.
// RUN: env LAMVILFLAGS=-fknown-headers=table %S/Inputs/compare.sh main.cpp ./out output
//--- main.cpp
#include "ends-later.h"
extern "C" int printf(const char *, ...);

int main() {
  printf("%d %d %d\n", in_function(), Around().in_member(), in_instance_of_other());
  Derived d;
  Second *s = &d;
  printf("%d %d\n", converted(&d), d.pick_this());
  printf("%d %d\n", int((char *)cast(s) - (char *)s), int((char *)cast_later(s) - (char *)s));
  printf("%d %d %d %d\n", Itself::is_complete, Itself::in_member, int(Itself::in_enum),
         Itself::Nested::in_member);
  printf("%d %d %d %d %d\n", in_variable, in_default(), Holder().in_initializer, Holder().in_default(),
         in_generic_lambda());
  printf("%d %d %d %d %d\n", in_operator(), in_friend(), of_template(), of_conversion(), redeclared->first);
}
//--- ends-later.h
#pragma once
struct Later;
template <class T, class = void> struct IsComplete {
  static constexpr int value = 0;
};
template <class T> struct IsComplete<T, decltype(void(sizeof(T)))> {
  static constexpr int value = 1;
};
inline int in_function() { return IsComplete<Later>::value; }
struct Around {
  int in_member() { return IsComplete<Later>::value; }
};
template <class T> int in_instance() { return IsComplete<T>::value; }
struct Later {};
// Its own class: IsComplete has one answer for each.
struct Other;
inline int in_instance_of_other() { return in_instance<Other>(); }
struct Other {};

struct First {
  int first = 1;
};
struct Second {
  int second = 2;
};
struct Derived;
inline int pick(Second *) { return 1; }
inline int pick(void *) { return 2; }
inline int converted(Derived *d) { return pick(d); }
inline Derived *cast(Second *s) { return (Derived *)s; }
struct Derived : First, Second {
  // Sees the whole class.
  int pick_this() { return pick(this); }
};
inline Derived *cast_later(Second *s) { return (Derived *)s; }

// Between its braces a class is incomplete, but has its bases.
template <int N> struct Number {
  static constexpr int value = N;
};
Number<1> which(Second *);
Number<2> which(void *);
struct Itself : First, Second {
  static constexpr int is_complete = IsComplete<Itself>::value;
  static constexpr int in_member = decltype(which((Itself *)nullptr))::value;
  enum { in_enum = decltype(which((Itself *)nullptr))::value };
  struct Nested {
    static constexpr int in_member = decltype(which((Itself *)nullptr))::value;
  };
};

// Initializers, default arguments and generic lambdas see what their declaration sees, or all of the class around it.
struct Last;
inline int in_variable = pick((Last *)nullptr);
inline int in_default(int n = pick((Last *)nullptr)) { return n; }
struct Holder {
  int in_initializer = pick((Last *)nullptr);
  int in_default(int n = pick((Last *)nullptr)) { return n; }
};
inline int in_generic_lambda() { return [](auto, Last *l) { return pick(l); }(0, nullptr); }
struct Last : First, Second {};

// A lambda finds only the operators that are declared in front of it.
struct Sum {};
constexpr int operator+(Sum, long) { return 1; }
inline int in_operator() { return [] { return Sum() + 0; }(); }
constexpr int operator+(Sum, int) { return 2; }

// Lookup by the types of arguments does not find the friends of a class that is defined later.
struct Befriended;
inline int hidden(void *) { return 1; }
inline int in_friend() { return hidden((Befriended *)nullptr); }
struct Befriended {
  friend int hidden(Befriended *) { return 2; }
};

// A class template and a conversion function that are defined later.
template <class T> struct Defined;
inline int of_template() { return IsComplete<Defined<int>>::value; }
template <class T> struct Defined {};
struct Converted;
template <class T> T &&value_of();
void take(long);
template <class T, class = void> struct IsTaken {
  static constexpr int value = 0;
};
template <class T> struct IsTaken<T, decltype(take(value_of<T &>()))> {
  static constexpr int value = 1;
};
inline int of_conversion() { return IsTaken<Converted>::value; }
struct Converted {
  operator int() const;
};

// A redeclaration sees more than the first declaration.
extern First *redeclared;
struct Middle : Second, First {
} inline middle;
First *redeclared = &middle;
