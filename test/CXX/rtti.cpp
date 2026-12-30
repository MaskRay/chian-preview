// RUN: %S/Inputs/compare.sh %s %t
#include <typeinfo>
#include <cxxabi.h>
extern "C" int printf(const char *, ...);
struct A { virtual ~A() {} int a = 1; }; struct B : A { int b = 2; }; struct M { virtual void m() {} int m1 = 3; };
struct C : B, M { int c = 4; }; struct D : virtual A { int d = 5; }; struct E : D, virtual B, M {}; struct P { int p; }; struct Q : P {};
struct T : private A {}; namespace { struct Hidden { virtual ~Hidden() {} }; } enum En { e }; struct Inc; struct Two : B, D { };
const std::type_info &ti = typeid(int); const std::type_info *tis[] = {&typeid(A), &typeid(Inc *), &typeid(int (*)(char)), &typeid(int A::*), &typeid(void (A::*)()), &typeid(En), &typeid(const volatile char *), &typeid(int[3]), &typeid(Hidden), &typeid(Q), &typeid(E), &typeid(T), &typeid(unsigned __int128 *)};
A *mk(int i) { if (i == 0) return new A; if (i == 1) return new B; if (i == 2) return new C; return i == 3 ? static_cast<D *>(new E) : nullptr; }
template <class T> void pointer() { auto &t = static_cast<const abi::__pbase_type_info &>(typeid(T)); printf("%s %x %s\n", t.name(), t.__flags, t.__pointee->name()); }
// The type of the elements has their qualifiers, and the information of a pointer has them as those of the array.
void arrays() {
  pointer<int (*)[3]>(); pointer<const int (*)[3]>(); pointer<const volatile int (*)[3][2]>(); pointer<const P (*)[]>(); pointer<const int(P::*)[2]>(); pointer<P *const (*)[3]>(); pointer<const P *(*)[3]>();
  static const int a[2] = {1, 2}; static int b[2] = {1, 2};
  try { throw &a; } catch (int (*)[2]) { printf("int\n"); } catch (const int (*p)[2]) { printf("const int %d\n", (*p)[1]); }
  try { throw &b; } catch (const int (*p)[2]) { printf("const int %d\n", (*p)[1]); }
}
int counter; int count() { return ++counter; }
int main() {
  arrays();
  printf("%s\n", ti.name());
  for (unsigned i = 0; i < sizeof(tis) / 8; ++i) printf("%s\n", tis[i]->name());
  for (int i = 0; i < 5; ++i) {
    A *p = mk(i); if (p) printf("%s ", typeid(*p).name());
    printf("%d %d %d %d\n", !!dynamic_cast<B *>(p), !!dynamic_cast<C *>(p), !!dynamic_cast<M *>(p), !!dynamic_cast<const E *>(p));
    if (M *m = dynamic_cast<M *>(p)) printf("%d %d\n", m->m1, dynamic_cast<A *>(m) == p);
    printf("%d\n", dynamic_cast<void *>(p) == p); delete p;
  }
  C c; A &r = c; printf("%d %d\n", dynamic_cast<C &>(r).c, dynamic_cast<M &>(r).m1); M &m = dynamic_cast<M &>(r); printf("%d\n", dynamic_cast<void *>(&m) == &c);
  P p; printf("%d %d\n", typeid(p) == typeid(P), typeid(r) == typeid(C)); printf("%s\n", typeid(p.p + 1.5).name()); printf("%d\n", (typeid(count()), count()));
  const A ca; printf("%d %d\n", typeid(ca) == typeid(A), typeid(const A &) == typeid(A)); B *up = &c; printf("%d\n", dynamic_cast<A *>(up) == &r);
}
