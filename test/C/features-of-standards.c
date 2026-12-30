// What __has_feature says for each standard
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=c99
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=c11
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=c17
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=c23
// expected-no-diagnostics
#if __has_feature(c_static_assert) != (__STDC_VERSION__ >= 201112L)
#error C11
#endif
#if __has_feature(c_fixed_enum) != (__STDC_VERSION__ > 201710L)
#error C23
#endif
#if !__has_extension(c_countof) || __has_feature(cxx_static_assert)
#error C99
#endif
