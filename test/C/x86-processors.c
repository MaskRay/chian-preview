// -march= of a processor predefines what clang does, also for extensions that only intrinsics use.
// DEFINE: %{macros} = -dM -E -xc /dev/null | grep -v '__VERSION__\|clang\|lamvil\|BITINT_MAXWIDTH\|FLT_EVAL_METHOD' | sort
// RUN: lamvil -fno-clang -march=nehalem %{macros} > %t && clang -march=nehalem %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=westmere %{macros} > %t && clang -march=westmere %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=sandybridge %{macros} > %t && clang -march=sandybridge %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=ivybridge %{macros} > %t && clang -march=ivybridge %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=core-avx2 %{macros} > %t && clang -march=haswell %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=broadwell %{macros} > %t && clang -march=broadwell %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=skylake %{macros} > %t && clang -march=skylake %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=alderlake %{macros} > %t && clang -march=alderlake %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=znver1 %{macros} > %t && clang -march=znver1 %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=znver2 %{macros} > %t && clang -march=znver2 %{macros} | diff %t -
// RUN: lamvil -fno-clang -march=znver3 %{macros} > %t && clang -march=znver3 %{macros} | diff %t -

// vaes and vpclmulqdq need AVX, and an extension turns on what it needs.
// RUN: lamvil -fno-clang -march=znver3 -mno-avx -mno-rdrnd %{macros} > %t && clang -march=znver3 -mno-avx -mno-rdrnd %{macros} | diff %t -
// RUN: lamvil -fno-clang -mvaes -mrdrnd -msse4a %{macros} > %t && clang -mvaes -mrdrnd -msse4a %{macros} | diff %t -

// The macros with the name of the processor are left out. With AVX-512, clang compiles.
// RUN: lamvil -march=native %{macros} | grep -v '__corei7\|__tune\|__znver' > %t && clang -march=native %{macros} | grep -v '__corei7\|__tune\|__znver' | diff %t -
// RUN: not lamvil -fno-clang -march=znver4 -fsyntax-only %s 2>&1 | FileCheck %s
// CHECK: -march is not supported yet
int x;
