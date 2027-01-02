// -remap-file=FROM;TO reads the contents of TO as FROM, as for a file that an editor has not saved.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: lamvil++ -fno-clang -E -P '-remap-file=sub/a.h;new-a.h' '-remap-file=absent.h;new-absent.h' main.cpp | FileCheck %s
// CHECK:      in_directory
// CHECK-NEXT: struct from_new { int member; } s; int i = s.member;
// CHECK-NEXT: from_new_absent

// The source by another path of the same file. FROM is then its name.
// RUN: lamvil++ -fno-clang -E -P '-remap-file=sub/../main.cpp;sub/b.cpp' main.cpp | FileCheck %s --check-prefix=SOURCE
// SOURCE: from_b "sub/../main.cpp"
// RUN: not lamvil++ -fsyntax-only '-remap-file=main.cpp;sub/b.cpp' main.cpp 2>&1 | FileCheck %s --check-prefix=ERROR
// ERROR: main.cpp:1:1: error:
// RUN: lamvil++ '-remap-file=main.cpp;new-a.h' -code-completion-at=main.cpp:2:46 main.cpp | FileCheck %s --check-prefix=CURSOR
// CURSOR: COMPLETION: member : int member
// RUN: not lamvil++ -fsyntax-only '-remap-file=main.cpp;none.h' main.cpp 2>&1 | FileCheck %s --check-prefix=NONE
// NONE: cannot read 'none.h'

//--- main.cpp
#if __has_include("absent.h")
#include "sub/b.h"
#include "sub/../sub/a.h"
#include "sub/a.h"
#include "absent.h"
#endif
//--- sub/a.h
from_a
//--- sub/b.h
in_directory
//--- sub/b.cpp
from_b __FILE__
//--- new-a.h
#pragma once
struct from_new { int member; } s; int i = s.member;
//--- new-absent.h
from_new_absent
