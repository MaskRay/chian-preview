// What __has_feature and __has_extension say for each standard
// RUN: %S/Inputs/verify.py %s -std=c++98
// RUN: %S/Inputs/verify.py %s -std=c++11
// RUN: %S/Inputs/verify.py %s -std=c++14
// RUN: %S/Inputs/verify.py %s -std=c++17
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++23
// RUN: %S/Inputs/verify.py %s -std=c++11 -fnew-frontend
// expected-no-diagnostics
#if __has_feature(cxx_access_control_sfinae) != (__cplusplus >= 201103L)
#error C++11
#endif
#if __has_feature(cxx_relaxed_constexpr) != (__cplusplus >= 201402L)
#error C++14
#endif
#if __has_extension(cxx_generalized_nttp) != (__cplusplus >= 202002L)
#error C++20
#endif
#if __has_extension(cxx_explicit_this_parameter) != (__cplusplus >= 202302L)
#error C++23
#endif
#if !__has_extension(cxx_defaulted_functions) || !__has_feature(cxx_exceptions) || !__has_feature(cxx_rtti)
#error C++98
#endif
#if __has_feature(c_static_assert) || __has_feature(c_fixed_enum)
#error C
#endif
