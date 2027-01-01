struct Later;
typedef struct Later Later;
struct Outer {
  struct Inner {
    int i;
  } inner;
  enum Kind { first = 3, second } kind;
};
struct Later {
  int a, b;
};
struct Later *later(struct Inner *i);
typedef enum { from_typedef = 7 } Enum;
typedef struct Same {
  int x;
} Same;
int Outer(void);
inline static int addOne(int x) { return x + 1; }
static int oldStyle(a, b) int a;
char b;
{ return a * b; }
union Union;
union Union {
  int i;
  float f;
};
extern struct Only {
  int only;
} only;
extern int renamed(int) __asm__("other_name");
// What is declared again is not read later: a definition can be of what is used already, and a declaration can say how
// it is emitted.
static int after(void), chained(void), in_pointer(void), in_cleanup(int *), target(void);
static void made(void) __attribute__((constructor));
int callsAfter(void) {
  int x __attribute__((cleanup(in_cleanup))) = 0;
  return after() + x;
}
int (*pointer)(void) = in_pointer;
static int after(void) { return chained(); }
static int chained(void) { return 1; }
static int in_pointer(void) { return 2; }
static int in_cleanup(int *p) { return *p; }
static void made(void) {}
#ifdef __ELF__
int aliased(void) __attribute__((alias("target")));
#endif
static int target(void) { return 3; }
int later_weak(void) { return 4; }
int later_weak(void) __attribute__((weak));
inline int later_external(void) { return 5; }
int later_external(void);
int later_weak_variable = 6;
extern int later_weak_variable __attribute__((weak));
// With optimization glibc defines this way what it has declared. Such a definition waits.
#define GNU_INLINE extern __inline __attribute__((__gnu_inline__))
int abs(int x);
GNU_INLINE int abs(int x) { return x < 0 ? -x : x; }
int replaced_inline(void);
GNU_INLINE int replaced_inline(void) { return 12; }
// No library has it, so the call, which is in front of the definition, has to be inlined.
int nowhere_else(int x);
static __inline int calls_it(int x) { return nowhere_else(x); }
GNU_INLINE int nowhere_else(int x) { return x + 1; }
#ifdef UNREAD
int unread(void);
GNU_INLINE int unread(void) { return undeclared; }
#endif
#define ONE addOne(0)
// An underlying type is between the tag of an enumeration and its enumerators.
enum Wide : long { wide_value = 9 };
typedef enum : char { narrow_value = 3 } Narrow;
