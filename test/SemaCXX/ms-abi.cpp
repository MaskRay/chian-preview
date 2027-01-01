// RUN: lamvil++ -fno-clang -std=c++17 -target x86_64-linux -c %s -o %t.o && llvm-nm %t.o | FileCheck %s
// RUN: lamvil -fno-clang -target x86_64-linux -fsyntax-only -xc %s
// RUN: seq 7 | xargs -I{} sh -c 'lamvil++ -fno-clang -target x86_64-linux -DERRORS={} -c %s -o %t.o 2>&1 | grep error:' | FileCheck %s --check-prefix=ERR
// RUN: lamvil++ -fno-clang -target x86_64-linux -O1 -DRESULT -S -emit-llvm %s -o - | FileCheck %s --check-prefix=RESULT
// The calling convention is a part of the type of a function.
#define MS __attribute__((ms_abi))
typedef unsigned long(MS *Get)(int *, ...);
struct Services {
  Get get;
  int(MS *set)(int);
};
int MS declared(int);
int MS declared(int);
int(MS *pointer)(int) = declared;
int plain(int);
int __attribute__((sysv_abi, cdecl)) plain(int);
int isSet(struct Services *s) { return s->set != 0; }
#ifdef __cplusplus
template <class T> constexpr bool is_plain = false;
template <class R, class... A> constexpr bool is_plain<R (*)(A...)> = true;
static_assert(is_plain<decltype(&plain)> && !is_plain<decltype(pointer)>);
// CHECK: T _Z1aPU6ms_abiFiiES0_
void a(int(MS *)(int), int(MS *)(int)) {}
// CHECK: T _Z1bM8ServicesU6ms_abiKDoFvvE
void b(void (MS Services::*)() const noexcept) {}
#ifdef RESULT
// With ms_abi, get() writes 16 bytes, also to the padding that has `t`.
// RESULT-LABEL: @_ZN7DerivedC2Ev(
// RESULT: call win64cc void @_Z3getv(ptr sret(i8) [[COPY:%.*]])
// RESULT-NEXT: call void @llvm.memcpy.p0.p0.i64(ptr %{{.*}}, ptr [[COPY]], i64 9,
struct Padded { Padded(); long l; char c; };
Padded MS get();
struct Derived : Padded { char t; Derived(); };
Derived::Derived() : Padded(get()), t(3) {}
#endif
#endif
#if ERRORS == 1
int(MS *wrong)(int) = plain; // ERR: cannot initialize a variable of type 'int (*)(int) __attribute__((ms_abi))'
#elif ERRORS == 2
int MS plain(int); // ERR-NEXT: function declared 'ms_abi' here was previously declared without calling convention
#elif ERRORS == 3
int MS __attribute__((preserve_none)) both(int); // ERR-NEXT: preserve_none and ms_abi attributes are not compatible
#elif ERRORS == 4
int call(struct Services *s) { return s->set(1); } // ERR-NEXT: call ms_abi is not supported yet
#elif ERRORS == 5
int MS defined(int i) { return i; } // ERR-NEXT: function ms_abi is not supported yet
#elif ERRORS == 6
int MS __attribute__((sysv_abi)) both(int); // ERR-NEXT: cdecl and ms_abi attributes are not compatible
#elif ERRORS == 7
int __attribute__((sysv_abi)) declared(int); // ERR-NEXT: function declared 'cdecl' here was previously declared 'ms_abi'
#endif
