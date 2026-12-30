// RUN: %S/Inputs/verify.py %s -std=c++17
// Copies of volatile parts
struct CS {
  bool b;
};
class CC {
  volatile union {
    char f;
    int r;
  } s[5];
  CS cs{true};
  CC t() { return *this; } // expected-error {{call to implicitly-deleted copy constructor of 'CC}}
};
struct V1 {
  volatile CS c;
};
V1 v1a;
V1 v1b = v1a; // expected-error {{call to implicitly-deleted copy constructor of 'V1}}
void f1() {
  v1a = v1b; // expected-error {{object of type 'V1' cannot be assigned because its copy assignment operator is implicitly deleted}}
  V1 z = static_cast<V1 &&>(v1a); // expected-error {{call to implicitly-deleted copy constructor of 'V1}}
}
struct VC {
  VC(const volatile VC &);
  VC();
  void operator=(const VC &) volatile;
};
struct V2 {
  volatile VC c;
};
V2 v2a;
V2 v2b = v2a;
void f2() { v2a = v2b; } // expected-error {{object of type 'V2' cannot be assigned because its copy assignment operator is implicitly deleted}}
struct V3 {
  volatile int c;
};
V3 v3a;
V3 v3b = v3a;
void f3() { v3a = v3b; }
struct V4 {
  volatile V3 c;
};
V4 v4a;
V4 v4b = v4a; // expected-error {{call to implicitly-deleted copy constructor of 'V4}}
struct V5 {
  volatile struct {
    int i;
  };
};
V5 v5a;
V5 v5b = v5a;
void f5() { v5a = v5b; }
static_assert(!__is_constructible(V4, const V4 &) && __is_constructible(V3, V3) &&
              __is_constructible(V2, V2));
