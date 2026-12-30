// RUN: %S/Inputs/verify.py %s -std=c11
// Declarations of C
void f1(int);
void f1() {} // expected-error {{conflicting types for 'f1}}
void f2(int, ...);
void f2(); // expected-error {{conflicting types for 'f2}}
void f3(int);
void f3();
void f3(n) int n; {}
inline int v1; // expected-error {{'inline' can only appear on functions}}
typedef inline int T1; // expected-error {{'inline' can only appear on functions}}
int f4(inline int a); // expected-error {{'inline' can only appear on functions}}
void f5(void) {
  _Thread_local int j = 13; // expected-error {{'_Thread_local' variables must have global storage}}
  static _Thread_local int k = 14;
  extern _Thread_local int l;
}
void f6(void);
void f7(void) { f6(); }
void f8(void) __asm__("hose");
void f8(void) __asm__("hair"); // expected-error {{conflicting asm label}}
void f9(void) __asm__("hose");
void f9(void) __asm__("hose");
struct foo {
  int arr[10];
  int x;
};
struct foo Y[10] = {
    [4].arr[2] = 4,
    [5].arr[2] 4 // expected-error {{expected '=' or another designator}}
};
struct foo Z = {x : 3, .arr = {[1] 2, [2] = 3}};
struct foo W = {.x 3}; // expected-error {{expected '=' or another designator}}
