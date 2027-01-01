// Prefixes of paths are replaced in strings of the program and in the debug information.
// RUN: rm -rf %t && mkdir -p %t/src && cp %s %t/src/a.cpp && cd %t/src
// RUN: lamvil++ -fno-clang -g -S %t/src/a.cpp -ffile-prefix-map=%t=/new -o - | FileCheck %s --check-prefixes=MACRO,DEBUG
// RUN: lamvil++ -fno-clang -g -S %t/src/a.cpp -fmacro-prefix-map=%t=/new -o - | FileCheck %s --check-prefixes=MACRO,OLD-DEBUG
// RUN: lamvil++ -fno-clang -g -S %t/src/a.cpp -fdebug-prefix-map=%t=/new -o - | FileCheck %s --check-prefixes=OLD-MACRO,DEBUG
// The longest prefix counts for macros, and the last one that matches for debug information.
// RUN: lamvil++ -fno-clang -g -S %t/src/a.cpp -ffile-prefix-map=%t/src=/long -ffile-prefix-map=%t=/new -o - | FileCheck %s --check-prefixes=LONG,DEBUG
// RUN: lamvil++ -fno-clang -E %t/src/a.cpp -ffile-prefix-map=%t=/new | FileCheck %s --check-prefix=MACRO-E
// MACRO-E: names[] = {"/new/src/a.cpp", "/new/src/a.cpp",
// RUN: lamvil++ -fno-clang -g -S a.cpp -ffile-compilation-dir=/where -o - | FileCheck %s --check-prefix=WHERE
// RUN: not lamvil++ -fno-clang -c a.cpp -ffile-prefix-map=x 2>&1 | FileCheck %s --check-prefix=INVALID
// INVALID: error:

// OLD-DEBUG: .file 0 "{{.*}}prefix-maps.cpp.tmp/src" "{{.*}}prefix-maps.cpp.tmp/src/a.cpp"
// DEBUG: .file 0 "/new/src" "/new/src/a.cpp"
// WHERE: .file 0 "/where" "a.cpp"

const char *const names[] = {__FILE__, __BASE_FILE__, __builtin_FILE()};
extern auto &used = names;
extern const char *function;
template <class T> const char *name() { return __PRETTY_FUNCTION__; }
const char *function = [](auto x) { return name<decltype(x)>(); }([] {});
// OLD-MACRO-DAG: "{{.*}}prefix-maps.cpp.tmp/src/a.cpp
// MACRO-DAG: "/new/src/a.cpp
// MACRO-DAG: (lambda at /new/src/a.cpp:
// LONG-DAG: "/long/a.cpp
// LONG-DAG: (lambda at /long/a.cpp:
