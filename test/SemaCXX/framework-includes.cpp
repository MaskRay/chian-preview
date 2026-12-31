// RUN: %S/Inputs/verify.py %s -std=c++20 -F %S/Inputs/Frameworks
// RUN: %S/Inputs/verify.py %s -std=c++20 -iframework%S/Inputs/Frameworks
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
