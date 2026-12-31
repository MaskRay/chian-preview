// RUN: %S/Inputs/verify.py %s -std=c++20
// A computed goto may lead to each label whose address is taken, and runs no destructor.
struct S {
  int i;
  S(int i = 0);
  ~S();
};
void done(int *);

int intoArray(int n) {
  void *t[] = {&&a};
  goto *t[0]; // expected-error {{cannot jump from this indirect goto statement to one of its possible targets}}
  {
    int v[n];
  a:
    return v[0];
  }
}
int intoInitialized(int n) {
  void *t[] = {&&a, &&b};
  goto *t[n]; // expected-error {{cannot jump from this indirect goto statement to one of its possible targets}}
  {
    int x = 3;
  a:
    return x;
  }
b:
  return 2;
}
int intoTry(int n) {
  void *t[] = {&&a};
  goto *t[n]; // expected-error {{cannot jump from this indirect goto statement to one of its possible targets}}
  try {
  a:
    return 1;
  } catch (...) {
  }
  return 2;
}
int outOfDestroyed(int n) {
  void *t[] = {&&a};
  {
    S x;
    goto *t[n]; // expected-error {{cannot jump from this indirect goto statement to one of its possible targets}}
  }
a:
  return 1;
}
int outOfExtended(int n) {
  void *t[] = {&&a};
  {
    const S &x = S(4);
    goto *t[n]; // expected-error {{cannot jump from this indirect goto statement to one of its possible targets}}
  }
a:
  return 1;
}
int outOfCleanup(int n) {
  void *t[] = {&&a};
  {
    int x __attribute__((cleanup(done))) = n;
    goto *t[n]; // expected-error {{cannot jump from this indirect goto statement to one of its possible targets}}
  }
a:
  return 1;
}
int withoutLabels(void *p) {
  goto *p; // expected-error {{indirect goto in function with no address-of-label expressions}}
}
template <class T> int ofType(int n) {
  void *t[] = {&&a};
  {
    T x;
    goto *t[n]; // expected-error {{cannot jump from this indirect goto statement to one of its possible targets}}
  }
a:
  return 1;
}
template int ofType<int>(int);
template int ofType<S>(int); // expected-note {{in instantiation of function template specialization 'ofType<S>' requested here}}

// Valid.
int outOfTrivial(int n) {
  void *t[] = {&&a, &&b};
  {
    int x = 3;
    const int &r = 4;
    goto *t[n];
  }
a:
  return 1;
  {
    int x;
  b:
    return 2;
  }
}
int direct(int n) {
  void *t[] = {&&b};
  {
    S x;
    if (n)
      goto *&&a; // It is "goto a;", and `a` is no target of the other.
  }
  goto *t[0];
  {
    S x;
    return 3;
  }
a:
  return 1;
b:
  return 2;
}
int ofLambda(int n) {
  void *t[] = {&&a};
  auto l = [](bool is_known) {
    if (is_known)
      goto *&&b;
    goto *(is_known ? nullptr : &&b);
  b:
    return 2;
  };
  goto *t[n];
a:
  S s;
  return l(true);
}
