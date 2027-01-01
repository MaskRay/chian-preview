// The values that the attribute ms_abi passes in registers and by address, as clang does.
// RUN: lamvil -fno-clang -O1 -S -emit-llvm -o - %s | FileCheck %s
// RUN: not lamvil -fno-clang -c -o /dev/null -DVARIADIC %s 2>&1 | FileCheck --check-prefix=VARIADIC %s
// RUN: not lamvil -fno-clang -c -o /dev/null -DWIDE %s 2>&1 | FileCheck --check-prefix=WIDE %s
#define MS __attribute__((ms_abi))
#define T(name, ...)                                                                                                   \
  typedef __VA_ARGS__ T_##name;                                                                                        \
  T_##name MS name(T_##name x) { return x; }                                                                           \
  T_##name call_##name(T_##name MS (*f)(T_##name), T_##name *x) { return f(*x); }

// CHECK: define dso_local win64cc i32 @s4(i32 %
// CHECK-LABEL: @call_s4(
// CHECK: call win64cc i32 %{{.*}}(i32 %
T(s4, struct { short a, b; })
// CHECK: define dso_local win64cc ptr @sp(ptr %
T(sp, struct { char *p; })
// CHECK: define dso_local win64cc i64 @cf(i64 %
T(cf, _Complex float)
// CHECK: define dso_local win64cc zeroext i1 @b(i1 zeroext %
T(b, _Bool)
// CHECK: define dso_local win64cc i8 @sc(i8 %
// CHECK-LABEL: @call_sc(
// CHECK: call win64cc i8 %{{.*}}(i8 %
T(sc, signed char)
// CHECK: define dso_local win64cc void @s3(ptr sret(i8) noalias align 1 dereferenceable(3) %{{.*}}, ptr align 1 dereferenceable(3) %
// CHECK-LABEL: @call_s3(
// CHECK: call void @llvm.memcpy.p0.p0.i64(ptr [[COPY:%.*]], ptr %{{.*}}, i64 3,
// CHECK: call win64cc void %{{.*}}(ptr sret(i8) %{{.*}}, ptr [[COPY]])
T(s3, struct { char a[3]; })
// CHECK: define dso_local win64cc void @s16(ptr sret(i8) noalias align 8 dereferenceable(16) %{{.*}}, ptr align 8 dereferenceable(16) %
T(s16, struct { long a, b; })
// CHECK: define dso_local win64cc void @cd(ptr sret(i8)
T(cd, _Complex double)

int MS variadic(int n, ...);
// CHECK-LABEL: @call_variadic(
// CHECK: call win64cc i32 (...) @variadic(i32 1, double 0x3FF8000000000000, ptr %{{.*}}, i32 3)
int call_variadic(struct { int a[3]; } *p) { return variadic(1, 1.5f, *p, (char)3); }

// Other attributes keep the convention.
// CHECK-LABEL: @call_noreturn(
// CHECK: call win64cc void %
void call_noreturn(void __attribute__((noreturn)) (MS *f)(void)) { f(); }
void MS stop(int);
__attribute__((noreturn)) void stop(int);
// CHECK-LABEL: @call_stop(
// CHECK: call win64cc void @stop(
void call_stop(void) { stop(1); }

#ifdef VARIADIC
// VARIADIC: ms-abi.c: variadic function with the attribute 'ms_abi' is not supported yet
int MS variadic(int n, ...) { return n; }
#endif
#ifdef WIDE
// WIDE: ms-abi.c: argument or result of this type with the attribute 'ms_abi' is not supported yet
void MS wide(long double x) {}
#endif
