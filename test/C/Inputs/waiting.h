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
#define ONE addOne(0)
