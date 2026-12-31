// An explicit instantiation of a class makes the members that have a definition by then, and no others. What
// is defaulted in the class is made only where something uses it.
// RUN: clang++ -w -std=c++20 -c %s -o %t.o && nm %t.o | cut -c18- | sort > %t.names
// RUN: lamvil++ -fno-clang -w -std=c++20 -c %s -o %t.o && nm %t.o | cut -c18- | sort | diff %t.names -
template <int N> struct A {
  int undefined() const;
  int later() const;
  int defined() const { return 1; }
  int before() const;
  static int data, data2;
  static const int in_class = 3;
  static inline int here = 4;
  struct M {
    int m() const;
    int n() const;
  };
};
template <int N> int A<N>::data2 = 1;
template <int N> int A<N>::before() const { return 6; }
template <int N> int A<N>::M::m() const { return 7; }
template struct A<3>;
template <int N> int A<N>::later() const { return 3; }
template <int N> int A<N>::M::n() const { return 7; }
template <int N> int A<N>::data = 6;
template struct A<4>;
int g() { return A<5>().later(); }
template struct A<5>;
template struct A<6>;
int h() { return A<6>().later() + A<7>::data; }

struct Part {
  Part();
  Part(const Part &);
  ~Part();
  Part &operator=(const Part &);
  bool operator==(const Part &) const;
};
template <class T> struct Implicit {
  T t;
  Implicit() = default;
  Implicit(const Implicit &) = default;
  ~Implicit() = default;
  Implicit &operator=(const Implicit &) = default;
  bool operator==(const Implicit &) const = default;
};
template struct Implicit<Part>;
template <class T> struct Assigned {
  T t;
  Assigned &operator=(const Assigned &);
};
template <class T> Assigned<T> &Assigned<T>::operator=(const Assigned &) = default;
template struct Assigned<Part>;

// A use of a defaulted member does not make it a part of the instantiation that is declared.
struct Member {
  Member() {}
};
template <class T> struct Defaulted {
  Defaulted() = default;
  Member m;
};
extern template struct Defaulted<int>;
struct Derived : Defaulted<int> {};
void derived() { Derived d; }
inline void unused() { Defaulted<int> d; }
template struct Defaulted<int>;

// In a system header, nothing has to name what is defined outside of its class.
# 1 "system.h" 1 3
template <class T> struct Outside {
  void f();
  struct In { void g(); };
};
template <class T> void Outside<T>::f() {}
template <class T> void Outside<T>::In::g() {}
template <class T> struct Count { static int n; };
template <class T> int Count<T>::n = 8;
// An explicit instantiation declaration counts, also if nothing names what qualifies its template.
namespace deep::er {
template <class T> struct Elsewhere { int get(); };
template <class T> int Elsewhere<T>::get() { return 7; }
using Short = Elsewhere<int>;
extern template struct deep::er::Elsewhere<int>;
}
# 1 "user.h" 1
template struct Outside<int>;
template int Count<int>::n;
int elsewhere(deep::er::Short s) { return s.get(); }

// A member with the attribute "used" is instantiated with its class.
#define USED __attribute__((used))
template <class T> struct Kept {
  USED int in_class() { return 1; }
  USED static int is_static() { return 2; }
  USED int outside();
  USED int without_definition();
  USED int deleted() = delete;
  int unused() { return T::none; }
  struct In { USED int in_nested() { return 3; } };
  int m;
};
template <class T> int Kept<T>::outside() { return 4; }
template <class T> struct FromKept : Kept<T> {};
int complete(FromKept<int> *p) { return sizeof *p; }
int only_nested(Kept<char>::In *p) { return sizeof *p; }
Kept<short> *incomplete;
extern template struct Kept<Member>;
int in_other_file(Kept<Member> *p) { return sizeof *p; }
