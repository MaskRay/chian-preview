// Before C++11 a template argument converts to the type of its parameter even if that changes the value.
// RUN: clang++ -w -std=c++98 -c %s -o %t.o && nm %t.o | cut -c18- | sort > %t.names
// RUN: lamvil++ -fno-clang -fnew-frontend -w -std=c++98 -c %s -o %t.o && nm %t.o | cut -c18- | sort | diff %t.names -
// RUN: not lamvil++ -fno-clang -fnew-frontend -w -std=c++11 -ferror-limit=0 -c %s -o %t.o 2>&1 | FileCheck %s
template <bool> struct Bool {};
template <unsigned char> struct Char {};
template <int> struct Int {};
// CHECK: [[@LINE+1]]:{{[0-9]+}}: error: non-type template argument evaluates to 100, which cannot be narrowed to type 'bool'
void a(Bool<100>) {}
// CHECK: [[@LINE+1]]:{{[0-9]+}}: error: non-type template argument evaluates to 256, which cannot be narrowed to type 'unsigned char'
void b(Char<256>) {}
// CHECK: [[@LINE+1]]:{{[0-9]+}}: error: non-type template argument evaluates to -1, which cannot be narrowed to type 'unsigned char'
void c(Char<-1>) {}
// CHECK: [[@LINE+1]]:{{[0-9]+}}: error: non-type template argument evaluates to 4294967295, which cannot be narrowed to type 'int'
void d(Int<4294967295u>) {}
void e(Bool<true>) {}
template <unsigned char C> void f(Char<C>) {}
template void f<300>(Char<44>);
namespace n {
template <class T> struct Instantiated {
  int f() { return 1; }
};
} // namespace n
using namespace n;
// CHECK: [[@LINE+1]]:{{[0-9]+}}: error: explicit instantiation of 'n::Instantiated' must occur in namespace 'n'
template struct Instantiated<int>;
