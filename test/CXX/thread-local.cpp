// thread_local variables with constructors, also from other files.
// RUN: %S/Inputs/compare.sh %s %t
// RUN: clang++ -w -DOTHER -c %s -o %t.other.o && lamvil -w -fno-clang -DOTHER -c %s -o %t.own.o
// RUN: clang++ -w -DUSES -c %s -o %t.uses.o && lamvil -w -fno-clang -DUSES -c %s -o %t.uses.own.o
// RUN: clang++ %t.uses.o %t.other.o -o %t.ref2 && %t.ref2 > %t.expected2
// RUN: clang++ %t.uses.own.o %t.other.o -o %t.1 && %t.1 | diff %t.expected2 -
// RUN: clang++ %t.uses.o %t.own.o -o %t.2 && %t.2 | diff %t.expected2 -
// RUN: clang++ %t.uses.own.o %t.own.o -o %t.3 && %t.3 | diff %t.expected2 -
extern "C" int printf(const char *, ...); extern "C" int pthread_create(unsigned long *, const void *, void *(*)(void *), void *); extern "C" int pthread_join(unsigned long, void **);
struct T { const char *name; int i; T(const char *n) : name(n), i(0) { printf("+%s ", n); } ~T() { printf("-%s%d ", name, i); } };
inline int g(int i) { printf("g%d ", i); return i; }
extern thread_local T other; extern thread_local int number, plain; extern __thread int old; inline thread_local T shared("shared"); inline thread_local int inline_number = 3; struct S { static thread_local int member; static inline thread_local T own{"own"}; };
#ifndef USES
thread_local T other("other"); thread_local int number = g(1), plain = 5; __thread int old = 6; thread_local int S::member = g(2);
#endif
#ifndef OTHER
static thread_local T internal("internal"); static thread_local int unused = g(3); thread_local int &reference = number;
int f() { thread_local T local("local"); static thread_local int n = g(4); static __thread int k = 8; return ++local.i + n++ + k++; }
// Each thread has its own temporaries. A variable of a template starts when it is used.
struct Q { int i; constexpr Q(int i) : i(i) {} ~Q() { printf("~Q%d ", i); } }; thread_local Q &&moved = Q(1); thread_local const int &five = 5; template <class A> struct Box { static thread_local A a; static thread_local int n; }; template <class A> thread_local A Box<A>::a("box"); template <class A> thread_local int Box<A>::n = g(sizeof(A)); template <class A> thread_local int unused_too = g(20);
void temporaries() { thread_local Q &&local = Q(3); printf("%d %d %d %d %d\n", ++moved.i, ++local.i, ++const_cast<int &>(five), ++Box<T>::a.i, Box<char>::n++); }
void *run(void *) { temporaries(); ++other.i; printf("%d %d %d %d %d ", number++, plain++, old++, S::member++, inline_number++); ++shared.i, ++S::own.i, ++internal.i; reference += 10; printf("%d %d %d\n", f(), f(), number); return 0; }
int main() { run(0); unsigned long t; for (int i = 0; i != 2; ++i) { pthread_create(&t, 0, run, 0); pthread_join(t, 0); printf("joined\n"); } run(0); }
#endif
