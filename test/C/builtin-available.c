// __builtin_available asks the library for versions of macOS behind the oldest one that the program runs on.
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -O1 -c -emit-llvm %s -o - | FileCheck %s
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -O1 -c -emit-llvm -x c++ %s -o - | FileCheck %s
// RUN: lamvil -fno-clang -O1 -c -emit-llvm %s -o - | FileCheck %s --check-prefix=ELF
// ELF-NOT: VersionAtLeast
#ifdef __cplusplus
extern "C" {
#endif
_Static_assert(sizeof(__builtin_available(macOS 99, *)) == 1, "");
// CHECK-LABEL: define {{.*}}@minor(
// CHECK: call i32 @__isPlatformVersionAtLeast(i32 1, i32 15, i32 4, i32 0)
int minor(void) {
  if (__builtin_available(iOS 18, macOS 15.4, *))
    return 1;
  return 0;
}
// 16.1.2 is 26.1.2.
// CHECK-LABEL: define {{.*}}@third(
// CHECK: call i32 @__isPlatformVersionAtLeast(i32 1, i32 26, i32 1, i32 2)
int third(void) { return __builtin_available(macosx 16_1_2, anyAppleOS 27, *) ? 3 : 4; }
// CHECK-LABEL: define {{.*}}@any(
// CHECK: call i32 @__isPlatformVersionAtLeast(i32 1, i32 27, i32 0, i32 0)
int any(void) { return __builtin_available(iOS 99, anyAppleOS 27, *) ? 3 : 4; }
// CHECK-LABEL: define {{.*}}@old(
// CHECK-NOT: call
// CHECK: ret i32 4
int old(void) {
  return __builtin_available(macOS 15.0, *) + __builtin_available(macos 10.16, *) + __builtin_available(iOS 99, *) +
         __builtin_available(macOSApplicationExtension 99, *);
}
#ifdef __cplusplus
}
#endif
