// Nothing in the file that includes it names any of this.
inline int body() { int *p = 1.5; return 0; } // expected-error {{cannot initialize a variable of type 'int *'}}
struct Size {
  int a[-1]; // expected-error {{negative size}}
};
struct Members {
  int f() { int *p = 1.5; return 0; } // expected-error {{cannot initialize a variable of type 'int *'}}
  struct Inner {
    int *p = 1.5; // expected-error {{'int *' with an rvalue of type 'double'}}
  };
};
void function(int *p = 1.5); // expected-error {{cannot initialize a parameter of type 'int *'}}
constexpr int *constant = 1.5; // expected-error {{cannot initialize a variable of type 'int *}}
typedef int Array[-1]; // expected-error {{negative size}}
