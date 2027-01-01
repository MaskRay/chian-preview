// The notes behind the use of a deleted function: where it is deleted, and for a defaulted one why.
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -fsyntax-only %s > %t 2>&1
// RUN: FileCheck %s --implicit-check-not=note: < %t
struct A { A() = delete; A(int); operator int() = delete; };
struct NoCopy { NoCopy(); NoCopy(const NoCopy &) = delete; };
struct HasNoCopy { int i; NoCopy n; };
struct Private { private: ~Private(); };
struct Derived : Private {};
struct NoDestructor { ~NoDestructor() = delete; };
struct Reference { int &r; };
struct Const { const int c; };
struct RValue { int &&r; };
struct Moved { Moved(Moved &&); };
union Variant { NoCopy n; int i; };
struct Later { NoCopy n; Later(); Later(const Later &) = default; };
struct Inherits : A { using A::A; NoDestructor n; };
struct Volatile { int i; volatile NoCopy n; };
struct Compared { A a; bool operator==(const Compared &) const = default; };
template <class T> void special(T);
template <> void special(int) = delete;
void f(A a, HasNoCopy &h, Reference r, Const c, RValue &v, Moved &m, Later &l, Compared &e, int x) {
  // CHECK:      :[[#@LINE+2]]:5: error: call to deleted constructor of 'A'
  // CHECK-NEXT: :4:12: note: 'A' has been explicitly marked deleted here
  A a1;
  // CHECK:      :[[#@LINE+2]]:7: error: conversion function from 'A' to 'int' invokes a deleted function
  // CHECK-NEXT: :4:34: note: 'operator int' has been explicitly marked deleted here
  int i = a;
  // CHECK:      :[[#@LINE+3]]:13: error: call to implicitly-deleted copy constructor of 'HasNoCopy'
  // CHECK-NEXT: :6:34: note: copy constructor of 'HasNoCopy' is implicitly deleted because field 'n' has a deleted copy constructor
  // CHECK-NEXT: :5:27: note: 'NoCopy' has been explicitly marked deleted here
  HasNoCopy h2 = h;
  // CHECK:      :[[#@LINE+2]]:11: error: call to implicitly-deleted default constructor of 'Derived'
  // CHECK-NEXT: :8:8: note: default constructor of 'Derived' is implicitly deleted because base class 'Private' has an inaccessible destructor
  Derived d;
  // CHECK:      :[[#@LINE+2]]:13: error: call to implicitly-deleted default constructor of 'Reference'
  // CHECK-NEXT: :10:25: note: default constructor of 'Reference' is implicitly deleted because field 'r' of reference type 'int &' would not be initialized
  Reference r2;
  // CHECK:      :[[#@LINE+2]]:9: error: call to implicitly-deleted default constructor of 'Const'
  // CHECK-NEXT: :11:26: note: default constructor of 'Const' is implicitly deleted because field 'c' of const-qualified type 'const int' would not be initialized
  Const c2;
  // CHECK:      :[[#@LINE+2]]:5: error: object of type 'Reference' cannot be assigned
  // CHECK-NEXT: :10:25: note: copy assignment operator of 'Reference' is implicitly deleted because field 'r' is of reference type 'int &'
  r = r;
  // CHECK:      :[[#@LINE+2]]:5: error: object of type 'Const' cannot be assigned
  // CHECK-NEXT: :11:26: note: copy assignment operator of 'Const' is implicitly deleted because field 'c' is of const-qualified type 'const int'
  c = c;
  // CHECK:      :[[#@LINE+2]]:10: error: call to implicitly-deleted copy constructor of 'RValue'
  // CHECK-NEXT: :12:23: note: copy constructor of 'RValue' is implicitly deleted because field 'r' is of rvalue reference type 'int &&'
  RValue v2 = v;
  // CHECK:      :[[#@LINE+2]]:9: error: call to implicitly-deleted copy constructor of 'Moved'
  // CHECK-NEXT: :13:16: note: copy constructor of 'Moved' is implicitly deleted because it has a user-declared move constructor
  Moved m2 = m;
  // CHECK:      :[[#@LINE+2]]:11: error: call to implicitly-deleted default constructor of 'Variant'
  // CHECK-NEXT: :14:24: note: default constructor of 'Variant' is implicitly deleted because variant field 'n' has a non-trivial default constructor
  Variant u;
  // CHECK:      :[[#@LINE+4]]:9: error: call to implicitly-deleted copy constructor of 'Later'
  // CHECK-NEXT: :15:35: note: explicitly defaulted function was implicitly deleted here
  // CHECK-NEXT: :15:23: note: copy constructor of 'Later' is implicitly deleted because field 'n' has a deleted copy constructor
  // CHECK-NEXT: :5:27: note: 'NoCopy' has been explicitly marked deleted here
  Later l2 = l;
  // CHECK:      :[[#@LINE+3]]:12: error: constructor inherited by 'Inherits' from base class 'A' is implicitly deleted
  // CHECK-NEXT: :16:48: note: constructor inherited by 'Inherits' is implicitly deleted because field 'n' has a deleted destructor
  // CHECK-NEXT: :9:23: note: '~NoDestructor' has been explicitly marked deleted here
  Inherits j(1);
  // CHECK:      :[[#@LINE+2]]:5: error: object of type 'Compared' cannot be compared
  // CHECK-NEXT: :18:29: note: explicitly defaulted function was implicitly deleted here
  e == e;
  // CHECK:      :[[#@LINE+2]]:3: error: call to deleted function 'special'
  // CHECK-NEXT: :20:18: note: 'special' has been explicitly marked deleted here
  special(1);
  auto lambda = [x] { return x; };
  // CHECK:      :[[#@LINE+2]]:10: error: object of type '(lambda)' cannot be assigned
  // CHECK-NEXT: :[[#@LINE-2]]:17: note: lambda expression begins here
  lambda = lambda;
}
// CHECK:      :[[#@LINE+2]]:25: error: attempt to use a deleted function
// CHECK-NEXT: :9:23: note: '~NoDestructor' has been explicitly marked deleted here
void g() { NoDestructor n = {}; }

// A deleted destructor overrides none that is not deleted, also if it is not declared.
struct Base { virtual ~Base(); };
struct Deleted { virtual ~Deleted() = delete; };
struct OfDeleted : Deleted { NoDestructor n; };
// CHECK:      :[[#@LINE+3]]:8: error: deleted function '~Implicit' cannot override a non-deleted function
// CHECK-NEXT: :[[#@LINE+2]]:39: note: destructor of 'Implicit' is implicitly deleted because field 'n' has a deleted destructor
// CHECK-NEXT: :9:23: note: '~NoDestructor' has been explicitly marked deleted here
struct Implicit : Base { NoDestructor n; };
// CHECK:      :[[#@LINE+3]]:{{.*}}: error: deleted function '~Defaulted' cannot override a non-deleted function
// CHECK-NEXT: note: explicitly defaulted function was implicitly deleted here
// CHECK-NEXT: note: destructor of 'Defaulted' is implicitly deleted because field 'p' has an inaccessible destructor
struct Defaulted : Base { Private p; ~Defaulted() = default; };
struct NoDelete { virtual ~NoDelete(); void operator delete(void *) = delete; };
// CHECK:      :[[#@LINE+2]]:8: error: deleted function '~OfNoDelete' cannot override a non-deleted function
// CHECK-NEXT: note: destructor of 'OfNoDelete' is implicitly deleted because no 'operator delete' can be called for it
struct OfNoDelete : NoDelete {};
struct Assigned;
struct WithAssignment { virtual Assigned &operator=(const Assigned &); };
// CHECK:      :[[#@LINE+2]]:8: error: deleted function 'operator=' cannot override a non-deleted function
// CHECK-NEXT: :[[#@LINE+1]]:41: note: copy assignment operator of 'Assigned' is implicitly deleted because field 'r' is of reference type 'int &'
struct Assigned : WithAssignment { int &r; };
// CHECK:      :[[#@LINE+5]]:9: error: call to implicitly-deleted default constructor of 'OfUnion'
// CHECK-NEXT: :[[#@LINE+3]]:27: note: default constructor of 'OfUnion' is implicitly deleted because field 'u' has a deleted default constructor
// CHECK-NEXT: :[[#@LINE+1]]:7: note: default constructor of 'AllConst' is implicitly deleted because all data members are const-qualified
union AllConst { const int i; const long l; };
struct OfUnion { AllConst u; };
OfUnion of_union;
