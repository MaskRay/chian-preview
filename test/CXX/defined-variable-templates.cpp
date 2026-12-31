// Which variables made from templates are defined here, and which another file has.
// RUN: clang++ -w -std=c++20 -c %s -o %t.o && nm %t.o | cut -c18- | sort > %t.nm
// RUN: lamvil++ -fno-clang -w -std=c++20 -c %s -o %t.o && nm %t.o | cut -c18- | sort | diff %t.nm -
template <class T> extern int v; int *p = &v<int>;
template <class T> struct S { static int w; template <class U> static int x; template <class U> static int x2; template <class U> static inline int x3 = 1; template <class U> static const int x4 = 4; template <class U> static constexpr int x5 = 5; }; int *q = &S<int>::w, *r = &S<int>::x<int>;
template <class T> template <class U> int S<T>::x2 = 2; int *r2 = &S<int>::x2<int>, *r3 = &S<int>::x3<int>; const int *r4 = &S<int>::x4<int>, *r5 = &S<int>::x5<int>;
template <class T> extern int y; int *s = &y<int>; template <class T> int y = 3;
template <class T> extern int z; template <> int z<char> = 3; template <> extern int z<int>; int *t = &z<int>;
template <> extern int z<long>; template <> int z<long> = 5; int *t2 = &z<long>;
template <> extern int z<short>; template <> int z<short>; int *t3 = &z<short>;
template <> extern int z<float>; int *t4 = &z<float>; template <> int z<float> = 7;
template <class T> int *z<T *>; int **t5 = &z<int *>; template <class T> extern int *z<T **>; int **t6 = &z<int **>;
template <class T> int a; int *a1 = &a<int>; template <class T> const int c = 3; const int *c1 = &c<int>;
template <class T> extern const int d = 3; const int *d1 = &d<int>; template <class T> inline int e = 3; const int *e1 = &e<int>;
template <> template <> int S<char>::x<char>; int *f1 = &S<char>::x<char>; template <> template <> int S<char>::x<int> = 3; int *f2 = &S<char>::x<int>;
struct P { template <class T> static int g; template <class T> static int h; template <class T> static const int i = 3; }; int *g1 = &P::g<int>; template <class T> int P::h; int *h1 = &P::h<int>; const int *i1 = &P::i<int>; int i2 = P::i<char>;
template <> int P::g<char>; int *g2 = &P::g<char>; template <> int P::g<long>{}; int *g3 = &P::g<long>;
template <class T> thread_local int j; int *j1() { return &j<int>; } template <class T> extern thread_local int k; int *k1() { return &k<int>; }
template <class T> extern int l; template int l<int>; template <class T> int l = 4; extern template int l<char>; int *l1 = &l<char>;
// Null pointers to members in values of classes.
struct M { int a, b; }; struct Ms { int M::*p[2]; int n; }; union Mu { int M::*p; int n; }; struct Mw { int n; Mu u; };
template <Ms> int m; int *m1 = &m<Ms{}>, *m2 = &m<Ms{&M::a}>, *m3 = &m<Ms{{nullptr, &M::b}}>, *m4 = &m<Ms{{}, 1}>;
template <Mu> int n; int *n1 = &n<Mu{nullptr}>, *n2 = &n<Mu{&M::b}>, *n3 = &n<Mu{.n = 0}>; template <Mw> int o; int *o1 = &o<Mw{1, {nullptr}}>;
// Pointers to the first member there, whose offset is 0.
union Mv { int n; int M::*p; }; union Mx { Ms s; char c; }; int *n4 = &n<Mu{&M::a}>, *n5 = &n<Mu{}>, *o2 = &o<Mw{}>, *o3 = &o<Mw{0, {&M::a}}>, *o4 = &o<Mw{0, {.n = 0}}>;
template <Mv> int q1; int *q2 = &q1<Mv{.p = &M::a}>, *q3 = &q1<Mv{.p = nullptr}>, *q4 = &q1<Mv{}>; template <Mx> int r1; int *r6 = &r1<Mx{}>, *r7 = &r1<Mx{{{nullptr, &M::a}}}>, *r8 = &r1<Mx{.c = 0}>;
// The member of a union in a union.
union My { short k; short s[2]; int n; }; union Mz { My u; char c; My v[2]; }; template <Mz> int s1; int *s2 = &s1<Mz{.u = {.s = {0}}}>, *s3 = &s1<Mz{.u = {.k = 5}}>, *s4 = &s1<Mz{.v = {{}, {.n = 0}}}>, *s5 = &s1<Mz{}>;
