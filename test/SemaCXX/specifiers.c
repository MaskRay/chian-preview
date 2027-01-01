// RUN: %S/Inputs/verify.py %s -std=c11
// Specifiers of C.
typedef int f(void);
typedef f *fptr;
__restrict__ f *v2; // expected-error {{restrict requires a pointer or reference}}
__restrict__ fptr v3; // expected-error {{pointer to function type}}
f *__restrict__ v4; // expected-error {{pointer to function type}}
__restrict__ struct hallo; // expected-error {{restrict requires a pointer or reference}}
int *__restrict__ ok1, *__restrict__ *__restrict__ ok2;
int typedef defined(void) { } // expected-error {{function definition declared 'typedef'}}
extern extern int twice;
void g(void) { register register int x; }
struct test1 {
} // expected-error {{expected ';' after struct}}
void after(void) {}
__private_extern__ int hidden;
#pragma pack(push, 1
#pragma pack(
struct A8 { char a; long b; };
_Static_assert(sizeof(struct A8) == 16, "");

struct IncAtomic;
typedef const int const_int_t;
typedef int int_arr_t[3];
_Atomic(int(void)) at1; // expected-error {{_Atomic cannot be applied to function type}}
_Atomic(struct IncAtomic) at2; // expected-error {{_Atomic cannot be applied to incomplete type}}
_Atomic(int[10]) at3; // expected-error {{_Atomic cannot be applied to array type}}
_Atomic(const int) at4; // expected-error {{_Atomic cannot be applied to qualified type}}
_Atomic(_Atomic(int)) at5; // expected-error {{_Atomic cannot be applied to atomic type}}
_Atomic(void) at6; // expected-error {{_Atomic cannot be applied to incomplete type}}
_Atomic f at7; // expected-error {{_Atomic cannot be applied to function type}}
_Atomic int_arr_t at8; // expected-error {{_Atomic cannot be applied to array type}}
_Atomic struct IncAtomic at9; // expected-error {{_Atomic cannot be applied to incomplete type}}
typedef _Atomic _Atomic _Atomic(int) at_ok1;
typedef _Atomic(int) at_ok1;
typedef _Atomic const_int_t at_ok2;
typedef const _Atomic(int) at_ok2;
_Atomic __auto_type at_ok3 = 1;

typedef __attribute__((aligned(8))) int aligned_int8;
typedef __attribute__((aligned(1))) int aligned_int1;
enum __attribute__((aligned(8))) aligned_enum8 { AE8 };
_Static_assert(_Alignof(_Atomic(aligned_int8)) == 8, "");
_Static_assert(_Alignof(_Atomic(aligned_int1)) == 4, "");
_Static_assert(_Alignof(enum aligned_enum8) == 8, "");
_Static_assert(_Alignof(_Atomic(enum aligned_enum8)) == 8, "");
_Static_assert(sizeof(_Atomic(enum aligned_enum8)) == sizeof(enum aligned_enum8), "");

int arr_s1(int[static]); // expected-error {{'static' may not be used without an array size}}
int arr_s2(int[static *]); // expected-error {{'static' may not be used with an unspecified variable length array size}}
int arr_s3(int[const static]); // expected-error {{'static' may not be used without an array size}}
int arr_s4(int[static const]); // expected-error {{'static' may not be used without an array size}}
int arr_s5(int[static 5]);
int arr_s6(int[static const 5]);
int arr_s7(int[const static 5]);

void asm_quals(void) {
  __asm__ __volatile__ __inline__ goto("" ::::ok);
  __asm__ __volatile__ __volatile__(""); // expected-error {{duplicate asm qualifier 'volatile'}}
  __asm__ __inline__ __inline__(""); // expected-error {{duplicate asm qualifier 'inline'}}
  __asm__ goto goto("" ::::ok); // expected-error {{duplicate asm qualifier 'goto'}}
ok:;
}

void asm_constraints(int x) {
  __asm__("" : "="(x)); // expected-error {{invalid output constraint '=' in asm}}
  __asm__("" : "=&"(x)); // expected-error {{invalid output constraint '=&' in asm}}
  __asm__("" : "=,="(x)); // expected-error {{invalid output constraint '=,=' in asm}}
  __asm__("" : "=i"(x)); // expected-error {{invalid output constraint '=i' in asm}}
  __asm__("" : "+n"(x)); // expected-error {{invalid output constraint '+n' in asm}}
  __asm__("" : "+#r"(x)); // expected-error {{invalid output constraint '+#r' in asm}}
  __asm__("" : "+&m"(x)); // expected-error {{invalid output constraint '+&m' in asm}}
  __asm__("" : "r"(x)); // expected-error {{invalid output constraint 'r' in asm}}
  __asm__("" : : ""(x)); // expected-error {{invalid input constraint '' in asm}}
  __asm__("" : : "=r"(x)); // expected-error {{invalid input constraint '=r' in asm}}
  __asm__("" : "=r"(x) : "1"(x)); // expected-error {{invalid input constraint '1' in asm}}
  __asm__("" : "+r"(x) : "0"(x)); // expected-error {{invalid input constraint '0' in asm}}
  __asm__("" : : "m"(x + 1)); // expected-error {{invalid lvalue in asm input for constraint 'm'}}
  __asm__("" : : "[missing]"(x)); // expected-error {{invalid input constraint '[missing]' in asm}}
  __asm__("" : [rw] "+r"(x) : "[rw]"(x)); // expected-error {{invalid input constraint '[rw]' in asm}}
  __asm__("" : "=ir"(x), "=nr"(x), "+&r"(x), "=&m"(x));
  __asm__("" : "=,g"(x));
  __asm__("" : "=r,=m"(x) : "r,r"(x));
  __asm__("" : [out] "=r"(x) : "[out]"(x));
}

// The operands that the text of an asm statement names.
void asm_text(int x) {
  __asm__("%0 %q1 %cc1 %k[y] %[z] %%3 %= %{|%}" : [y] "+r"(x) : [z] "r"(x));
  __asm__ goto("%2 %l2 %l[a] %l3" : "+r"(x) : : : a, b);
  __asm__("%9 %[y] %");
  __asm__("%2" : "+r"(x)); // expected-error {{invalid operand number in inline asm string}}
  __asm__("%99999999999999999999" : "+r"(x)); // expected-error {{invalid operand number in inline asm string}}
  __asm__("%[x]" : [y] "+r"(x)); // expected-error {{unknown symbolic operand name in inline assembly string}}
  __asm__("%[]" : [y] "+r"(x)); // expected-error {{empty symbolic operand name in inline assembly string}}
  __asm__("%[y" : [y] "+r"(x)); // expected-error {{unterminated symbolic operand name in inline assembly string}}
  __asm__("%" :); // expected-error {{invalid % escape in inline assembly string}}
  __asm__("%k" : "+r"(x)); // expected-error {{invalid % escape in inline assembly string}}
  __asm__("%$0" : "+r"(x)); // expected-error {{invalid % escape in inline assembly string}}
  __asm__("" : [y] "=r"(x) : [y] "r"(x)); // expected-error {{duplicate use of asm operand name "y"}}
  __asm__ goto("" : : [a] "r"(x) : : a); // expected-error {{duplicate use of asm operand name "a"}}
  __asm__ goto("" : : : : b, b); // expected-error {{duplicate use of asm operand name "b"}}
a:
b:;
}
void asm_goto_without_labels(int x) {
  __asm__ goto("" : : : "memory"); // expected-error {{expected ':'}}
}
void asm_goto_without_label(int x) {
  __asm__ goto("" : : : :); // expected-error {{expected identifier}}
}
