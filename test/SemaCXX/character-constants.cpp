// Characters and numbers. A character constant with a prefix has one character, and none has one of several units.
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -xc -std=c23
// A byte that is no UTF-8 is a character, as in old files.
// RUN: printf "_Static_assert('\351' == -23 && 'a\351' == 25065, \"\");" > %t.c && lamvil -fno-clang -c %t.c -o %t.o
int a1 = 'ab' + '\377' + u8'\xff' + u'\uffff' + U'\U0001F600' + L'\U0001F600' + '\u0040';
int a2 = '\u00e9';      // expected-error {{character too large for enclosing character literal type}}
int a3 = 'aé';          // expected-error {{character too large for enclosing character literal type}}
int a4 = u8'é';         // expected-error {{character too large for enclosing character literal type}}
int a5 = u'\U0001F600'; // expected-error {{character too large for enclosing character literal type}}
int a6 = u8'ab';        // expected-error {{Unicode character literals may not contain multiple characters}}
int a7 = L'ab';         // expected-error {{wide character literals may not contain multiple characters}}
#if 'ab' != 24930
#error
#endif
const void *s1 = u8"é\u00e9\xff", *s2 = u"\U0001F600", *s3 = "é";
const void *t1 = "\u12";    // expected-error {{incomplete universal character name}}
int t2 = '\U0001F60';       // expected-error {{incomplete universal character name}}
int o1 = '\o{41}' + '\o';    // expected-error {{expected '{' after '\o'}}
#define unused(x)
unused(\u12)
int a\u00e9; int a$ = sizeof(aé + a\u00E9);
int b\u0020c; // expected-error 1+ {{}}
// Octal numbers of C2y.
#if 0o17 != 15 || 0O1'0u != 8 || 0o0 != 0
#error
#endif
int n1[0o17 == 15 && 0O7'7ll == 63 && sizeof 0o37777777777 == 4 ? 1 : -1];
int n2 = 0o8; // expected-error {{invalid suffix 'o8'}}
// A delimited name of a character in an identifier, also in front of a line splice.
int a\u{c1}b, \u{0000000c9}; const int *p1 = &a\u00c1\
b, *p2 = &aÁb, *p3 = &É;
