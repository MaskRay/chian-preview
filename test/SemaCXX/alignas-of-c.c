// RUN: %S/Inputs/verify.py %s -std=c17
// Alignments that are too small
_Alignas(1) int a; // expected-error {{requested alignment is less than minimum alignment of 4 for type 'int}}
_Alignas(1) _Alignas(4) int b;
_Alignas(0) int c;
_Alignas(1) extern int d; // expected-error {{requested alignment is less than minimum alignment of 4 for type 'int}}
struct S { _Alignas(1) int x; // expected-error {{requested alignment is less than minimum alignment of 4 for type 'int}}
_Alignas(8) char y;
} s;
_Alignas(2) char arr[3];
_Alignas(1) int arr2[2]; // expected-error {{requested alignment is less than minimum alignment of 4 for type 'int[2]}}
void f(int n) { _Alignas(1) int x; // expected-error {{requested alignment is less than minimum alignment of 4 for type 'int}}
_Alignas(8) int v[n];
}
