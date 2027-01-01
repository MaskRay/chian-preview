// Syntax and placement of pragmas.
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: echo '#pragma STDC FENV_ROUND FE_UPWARD' | not lamvil -fno-clang -xc++ -fsyntax-only - 2>&1 | FileCheck %s
// CHECK: FENV_ROUND is not supported yet
// RUN: echo '#pragma float_control(except, on)' | not lamvil -fno-clang -xc++ -fsyntax-only - 2>&1 | FileCheck %s --check-prefix=EXCEPT
// EXCEPT: float_control(except, on) is not supported yet
// RUN: echo '#pragma clang fp reassociate(off) exceptions(strict)' | not lamvil -fno-clang -xc++ -fsyntax-only - 2>&1 | FileCheck %s --check-prefix=FP
// FP: #pragma clang fp exceptions is not supported yet

#pragma unknown_pragma foo bar

#pragma STDC FP_CONTRACT ON
namespace NS {
#pragma STDC FP_CONTRACT OFF
}
void fp_contract_ok() {
#pragma STDC FP_CONTRACT OFF
#pragma STDC FP_CONTRACT ON
}
void fp_contract_bad() {
  int x = 0;
#pragma STDC FP_CONTRACT ON // expected-error {{'#pragma fp_contract' can only appear at file scope or at the start of a compound statement}}
#pragma STDC FENV_ACCESS ON // expected-error {{'#pragma STDC FENV_ACCESS' can only appear at file scope or at the start of a compound statement}}
}
struct S1 {
#pragma STDC FP_CONTRACT ON // expected-error {{this pragma cannot appear in struct declaration}}
  float f;
};
union U1 {
  float f;
#pragma STDC FP_CONTRACT ON // expected-error {{this pragma cannot appear in union declaration}}
};
class C1 {
  float f;
#pragma STDC FP_CONTRACT ON // expected-error {{this pragma cannot appear in class declaration}}
};

#pragma float_control(push)
#pragma float_control(precise, off)
#pragma float_control(precise, on, push)
#pragma float_control(except, off)
#pragma float_control(pop)
#pragma float_control(pop)

#pragma clang fp reassociate(off)
#pragma clang fp reassociate(on) reassociate(off)

#pragma clang optimize off
#pragma clang optimize on
#define OPT_OFF off
#define OPT_ON on
#pragma clang optimize OPT_OFF
#pragma clang optimize OPT_ON
_Pragma("clang optimize off")
_Pragma("clang optimize on")
#pragma clang optimize on extra // expected-error {{unexpected extra argument 'extra' to '#pragma clang optimize'}}
#pragma clang optimize bad // expected-error {{unexpected argument 'bad' to '#pragma clang optimize'; expected 'on' or 'off'}}
#pragma clang optimize // expected-error {{missing argument to '#pragma clang optimize'; expected 'on' or 'off'}}

#pragma clang loop pipeline(disable) // expected-error {{expected unqualified-id}}
int top_var;

template <int V> void tmpl_loop(int n) {
#pragma clang loop vectorize_width(V) // expected-error {{invalid value '-1'; must be positive}}
  for (int i = 0; i < n; ++i) {}
}
template <char V> void tmpl_char(int n) {
#pragma clang loop vectorize_width(V) // expected-error {{invalid argument of type 'char'; expected an integer type}}
  for (int i = 0; i < n; ++i) {}
}
template <bool V> void tmpl_bool(int n) {
#pragma clang loop vectorize_width(V) // expected-error {{invalid argument of type 'bool'; expected an integer type}}
  for (int i = 0; i < n; ++i) {}
}

void loop_pragmas(int n) {
  tmpl_loop<4>(n);
  tmpl_loop<-1>(n);
  tmpl_char<'A'>(n);
  tmpl_bool<true>(n);

#pragma clang loop vectorize(enable) interleave(assume_safety) vectorize_predicate(disable)
#pragma clang loop vectorize_width(4, fixed) interleave_count(8) unroll(full) distribute(enable)
  for (int i = 0; i < n; ++i) {}

#pragma clang loop vectorize_width(scalable)
  for (int i = 0; i < n; ++i) {}

#pragma clang loop pipeline(disable)
  for (int i = 0; i < n; ++i) {}

#pragma clang loop pipeline_initiation_interval(4)
  for (int i = 0; i < n; ++i) {}

#pragma unroll
  for (int i = 0; i < n; ++i) {}
#pragma nounroll
  for (int i = 0; i < n; ++i) {}
#pragma unroll 0
  for (int i = 0; i < n; ++i) {}
#pragma GCC unroll(4)
  for (int i = 0; i < n; ++i) {}
#pragma unroll_and_jam 4
  for (int i = 0; i < n; ++i) {}
#pragma nounroll_and_jam
  for (int i = 0; i < n; ++i) {}

#pragma clang loop // expected-error {{missing option; expected vectorize, vectorize_width, interleave, interleave_count, unroll, unroll_count, pipeline, pipeline_initiation_interval, vectorize_predicate, or distribute}}
#pragma clang loop badopt(enable) // expected-error {{invalid option 'badopt'}}
#pragma clang loop vectorize // expected-error {{expected '('}}
#pragma clang loop vectorize(enable // expected-error {{expected ')'}}
#pragma clang loop vectorize() // expected-error {{missing argument; expected 'enable', 'assume_safety' or 'disable'}}
#pragma clang loop unroll() // expected-error {{missing argument; expected 'enable', 'full' or 'disable'}}
#pragma clang loop distribute() // expected-error {{missing argument; expected 'enable' or 'disable'}}
#pragma clang loop interleave_count() // expected-error {{missing argument; expected an integer value}}
#pragma clang loop vectorize(bad) // expected-error {{invalid argument; expected 'enable', 'assume_safety' or 'disable'}}
#pragma clang loop unroll(assume_safety) // expected-error {{invalid argument; expected 'enable', 'full' or 'disable'}}
#pragma clang loop distribute(assume_safety) // expected-error {{invalid argument; expected 'enable' or 'disable'}}
#pragma clang loop pipeline(enable) // expected-error {{invalid argument; expected 'disable'}}
#pragma clang loop vectorize_width(4, 8) // expected-error {{vectorize_width loop hint malformed}}
#pragma clang loop vectorize_width(4,) // expected-error {{vectorize_width loop hint malformed}}
#pragma clang loop vectorize_width(0) // expected-error {{invalid value '0'; must be positive}}
#pragma clang loop pipeline_initiation_interval(1.0) // expected-error {{invalid argument of type 'double'; expected an integer type}}
#pragma clang loop pipeline_initiation_interval(-1) // expected-error {{invalid value '-1'; must be positive}}
#pragma clang loop vectorize_width(3000000000) // expected-error {{value '3000000000' is too large}}
#pragma unroll(4 // expected-error {{expected ')'}}
#pragma unroll() // expected-error {{missing argument; expected an integer value}}
#pragma unroll - // expected-error {{expected expression}}
#pragma unroll 3000000000 // expected-error {{value '3000000000' is too large}}
#pragma unroll_and_jam(4 // expected-error {{expected ')'}}
#pragma unroll_and_jam() // expected-error {{missing argument; expected an integer value}}
  for (int i = 0; i < n; ++i) {}

#pragma clang loop vectorize(enable)
#pragma clang loop vectorize(disable) // expected-error {{duplicate directives 'vectorize(enable)' and 'vectorize(disable)'}}
#pragma clang loop interleave_count(4)
#pragma clang loop interleave(disable) // expected-error {{incompatible directives 'interleave(disable)' and 'interleave_count(4)'}}
#pragma clang loop pipeline(disable)
#pragma clang loop pipeline_initiation_interval(4) // expected-error {{incompatible directives 'pipeline(disable)' and 'pipeline_initiation_interval(4)'}}
#pragma unroll 4
#pragma clang loop unroll(disable) // expected-error {{incompatible directives 'unroll(disable)' and '#pragma unroll(4)'}}
#pragma unroll_and_jam 4
#pragma nounroll_and_jam // expected-error {{incompatible directives '#pragma nounroll_and_jam' and '#pragma unroll_and_jam(4)'}}
  for (int i = 0; i < n; ++i) {}

#pragma clang loop vectorize(enable)
  int a = n; // expected-error {{expected a for, while, or do-while loop to follow '#pragma clang loop'}}
#pragma unroll
  int b = a; // expected-error {{expected a for, while, or do-while loop to follow '#pragma unroll'}}
#pragma unroll_and_jam
  int c = b; // expected-error {{expected a for, while, or do-while loop to follow '#pragma unroll_and_jam'}}
  (void)c;

#pragma clang loop vectorize(enable)
} // expected-error {{expected statement}}
