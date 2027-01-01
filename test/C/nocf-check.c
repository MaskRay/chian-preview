// The attribute nocf_check is a part of the type with -fcf-protection=branch, and ignored without.
// RUN: lamvil -fno-clang -fcf-protection=branch -O1 -S -emit-llvm -o - %s | FileCheck %s
// RUN: lamvil -fno-clang -fsyntax-only -DIGNORED %s
// RUN: lamvil++ -fno-clang -fcf-protection=branch -fsyntax-only -xc++ %s
// RUN: not lamvil -fno-clang -fcf-protection=branch -fsyntax-only -DERROR %s 2>&1 | FileCheck --check-prefix=ERROR %s
#define N __attribute__((nocf_check))
typedef void N Unchecked(void);
typedef void Checked(void);

// CHECK: define dso_local void @unchecked() uwtable nocf_check {
void N unchecked(void) {}
// CHECK: define dso_local void @checked() uwtable {
void checked(void) {}
struct Services {
  void (N *start)(void);
  void (*stop)(void);
};
// CHECK-LABEL: @call(
// CHECK: call void %{{.*}}() nocf_check{{$}}
// CHECK: call void %{{.*}}(){{$}}
void call(struct Services *s) { s->start(), s->stop(); }
Unchecked *pointer = unchecked;
// The attribute also applies to the elements of an array, which have to be such functions. The call needs notrack then,
// which clang forgets.
// CHECK-LABEL: @call_element(
// CHECK: call void %{{.*}}() nocf_check{{$}}
void (*array[4])(void) N = {unchecked, unchecked};
void call_element(void) { array[1](); }

#ifdef __cplusplus
template <class T> constexpr bool is_checked = true;
template <class T> constexpr bool is_checked<T N()> = false;
static_assert(is_checked<Checked> && !is_checked<Unchecked>);
#elif defined IGNORED
_Static_assert(__builtin_types_compatible_p(Checked, Unchecked), "");
#else
_Static_assert(!__builtin_types_compatible_p(Checked, Unchecked), "");
#endif
#ifdef ERROR
// ERROR: error: conflicting types for 'checked'
void N checked(void);
#endif
