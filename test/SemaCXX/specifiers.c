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
