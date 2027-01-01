// C2y: a declaration is the condition of if and switch, or stands in front of it.
// RUN: %S/Inputs/verify.py %s -std=c17
void ifs(int n) {
  if (int i = n) i = 1; else i = 2;
  if (int i = n) { int i = 2; }
  if (int i = n; i > 1) return;
  if (int i; n) return;
  if (int i = 1; int j = n) return; // expected-error {{expected expression}}
  if (n = 1; n) return; // expected-error {{first clause in condition must be a declaration}}
  if (; n) return; // expected-error {{first clause in condition must be a declaration}}
  if (int i) return; // expected-error {{}}
}
void switches(int n) {
  switch (int i = n) { case 1: i = 2; }
  switch (int i = 2; i + n) { case 1: i = 2; }
  switch (double d = n) { default:; } // expected-error {{statement requires expression of integer type}}
}
void loops(int n) {
  while (int i = n) ; // expected-error {{}}
  for (; int i = n;) ; // expected-error {{expected expression}}
}
