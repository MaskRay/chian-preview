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
