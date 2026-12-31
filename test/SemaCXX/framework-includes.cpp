// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: %S/Inputs/verify.py main.cpp -std=c++20 -F Frameworks
// RUN: %S/Inputs/verify.py main.cpp -std=c++20 -iframeworkFrameworks
//--- main.cpp
// expected-no-diagnostics
// A framework in Demo is found from the headers of Demo, but not from here, whoever asks first.
#if __has_include(<Sub/Sub.h>)
#error
#endif
#include <Demo/Demo.h>
#if __has_include(<Sub/Sub.h>) || __has_include(<Demo.h>)
#error
#endif
static_assert(demo_val == 42);
//--- Frameworks/Demo.framework/Headers/Demo.h
#include <Sub/Sub.h>
constexpr int demo_val = sub_val;
//--- Frameworks/Demo.framework/Frameworks/Sub.framework/Headers/Sub.h
constexpr int sub_val = 42;
