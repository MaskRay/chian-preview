// RUN: %S/Inputs/verify.py %s -std=c++14
// Names from several namespaces and bases, friends of local classes, anonymous members, alignas
namespace A {
class X {};
struct Z {};
} // namespace A
namespace B {
void X(int);
int Z;
} // namespace B
namespace N1 {
using namespace A;
using namespace B;
void f() {
  X(1); // expected-error {{reference to 'X' is ambiguous}}
  X *p; // expected-error {{reference to 'X' is ambiguous}}
  struct Z z;
}
} // namespace N1
namespace N2 {
namespace C {
using A::X;
}
namespace D {
using B::X;
}
using namespace C;
using namespace D;
void f() { X(1); } // expected-error {{reference to 'X' is ambiguous}}
} // namespace N2
namespace N3 {
namespace C {
using A::X;
void X(int);
} // namespace C
namespace D {
using A::X;
void X(char);
} // namespace D
using namespace C;
using namespace D;
void f() {
  X(1);
  struct X x;
}
} // namespace N3
enum E2 {};
struct Ca {
  operator E2 &();
};
struct Cb {
  operator E2 &();
};
struct Cc : Cb, Ca {};
void takes(const E2 &);
const E2 &re(Cc c) {
  const E2 &e2 = c; // expected-error {{reference initialization of type 'const E2 &' with initializer of type 'Cc' is ambiguous}}
  E2 &e3 = c; // expected-error {{reference initialization of type 'E2 &' with initializer of type 'Cc' is ambiguous}}
  E2 e4 = c; // expected-error {{conversion from 'Cc' to 'E2' is ambiguous}}
  takes(c); // expected-error {{reference initialization of type 'const E2 &' with initializer of type 'Cc' is ambiguous}}
  return c; // expected-error {{reference initialization of type 'const E2 &' with initializer of type 'Cc' is ambiguous}}
}
void local() {
  void known();
  struct L {
    friend void unknown1(); // expected-error {{cannot define friend function in a local class definition}}
    friend void known();
    friend void takes(const E2 &); // expected-error {{cannot define friend function 'takes' in a local class definition; did you mean '::takes'?}}
    friend void ::takes(const E2 &);
    friend void inner() {} // expected-error {{cannot define friend function in a local class definition}}
  };
}
union U1 {
  int x = 1;
  int y = 2; // expected-error {{initializing multiple members of union}}
};
struct S1 {
  union {
    int x = 1;
    int y = 2; // expected-error {{initializing multiple members of union}}
  };
};
struct S2 {
  int data;
  union {
    int data; // expected-error {{member of anonymous union redeclares 'data}}
  };
  struct {
    int data; // expected-error {{member of anonymous struct redeclares 'data}}
  };
};
struct S3 {
  union {
    int a;
  };
  int a; // expected-error {{duplicate member 'a}}
  union {
    int b;
    int c;
  };
  union {
    int b; // expected-error {{member of anonymous union redeclares 'b}}
  };
};
typedef int T4 alignas(4); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
alignas(8) void falign(); // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
using T5 alignas(8) = int; // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
alignas(4) int alignme;
alignas(8) extern char al1[8];
struct alignas(8) Al;
struct alignas(16) Am;
enum alignas(16) En { en1 }; // expected-error {{'alignas' attribute cannot be applied to an enumeration}}
void par(alignas(8) int p) { // expected-error {{'alignas' attribute cannot be applied to a function parameter}}
  try {
  } catch (alignas(8) int q) { // expected-error {{'alignas' attribute cannot be applied to a 'catch' variable}}
  }
}
struct Bf {
  alignas(8) int b : 3; // expected-error {{'alignas' attribute cannot be applied to a bit-field}}
};
namespace spec {
template <class T> void f0() {}
namespace In {
template <class T> void f1();
template <class T> struct S;
inline namespace V {
template <class T> void f2();
}
} // namespace In
using namespace In;
using In::f1;
template <> void f0<int>();
template <> void f1<int>(); // expected-error {{no function template matches function template specialization 'f1}}
template <> void f2<int>(); // expected-error {{no function template matches function template specialization 'f2}}
template <> struct S<int>;
template <> void In::f1<char>();
template <> void In::f2<char>();
} // namespace spec
void spec2() {}
template <> void spec::f0<char>();
template <> void spec::f1<long>(); // expected-error {{no function template matches function template specialization 'f1}}
namespace valid {
namespace out {
namespace in {
class Tr {
public:
  int a;
};
int index;
} // namespace in
using namespace in;
template <class T> struct Lo {
  friend class Tr;
  Tr t;
  friend void fr(Tr);
};
struct Lo2 {
  friend class Tr;
  Tr t;
};
Lo<int> x;
Tr y;
} // namespace out
namespace index {
int gen(int);
struct St {
  static int s;
};
} // namespace index
using namespace valid::out::in;
int f() { return index::gen(1) + (index::gen(2)) + sizeof(index::St) + int(index::St::s); }
template <class T> int g(T t) {
  index::St u;
  const T &r(t);
  T &q{t};
  (void)(index::St *)0;
  return index::gen(t) + r;
}
int h() { return g(1); }
} // namespace valid

// A is a virtual base of D, which B::e hides, and a second subobject in the virtual base C, which nothing hides.
namespace same_class_in_two_virtual_bases {
struct A { int e; };
struct B : virtual A { long e; };
struct C : A, B {};
struct D : virtual A, virtual C {};
int f(D &d) { return d.e; } // expected-error {{member 'e' found in multiple base classes of different types}}
struct E : virtual A, B {};
long g(E &e) { return e.e; }
void h() {
  struct A { int e; };
  struct B : virtual A { long e; };
  struct C : A, B {};
  struct D : virtual A, virtual C {};
  D d;
  d.e = 1; // expected-error {{member 'e' found in multiple base classes of different types}}
}
} // namespace same_class_in_two_virtual_bases

// d.B::i converts d to B, which is ambiguous, although there is only one A::i.
namespace ambiguous_class_in_front_of_the_name {
struct A { int i; static int s; void f(); };
struct B : virtual A {};
struct C : B {};
struct D : B, C {
  void g() { B::f(); } // expected-error {{ambiguous conversion from derived class}}
};
int h(D &d) { return d.i + d.A::i + d.B::s; }
int k(D &d) { return d.B::i; } // expected-error {{ambiguous conversion from derived class}}
} // namespace ambiguous_class_in_front_of_the_name
