// RUN: %S/Inputs/verify.py %s -std=c++17
bool a = __builtin_available(macOS 14.0);     // expected-error {{must handle potential future platforms with '*'}}
bool b = __builtin_available(macOS, *);       // expected-error {{expected a version of the form 'major[.minor[.subminor]]'}}
bool c = __builtin_available(macOS 1.2.3.4, *); // expected-error {{expected a version of the form 'major[.minor[.subminor]]'}}
bool d = __builtin_available(14, *);          // expected-error {{expected a platform name here}}
template <class T> int e() { if (__builtin_available(*, macos 14.0, visionOS 1, macCatalystApplicationExtension 17)) return sizeof(T); return 0; }
int f = e<int>();
