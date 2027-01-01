// Which arrays at the end of a struct can have more elements, against clang at each level of the option.
// RUN: seq 0 3 | xargs -I{} sh -c 'clang -w -fstrict-flex-arrays={} %s -o %t.ref && lamvil -w -fno-clang -fstrict-flex-arrays={} %s -o %t && %t.ref > %t.expected && %t | diff %t.expected -'
// RUN: not lamvil -fno-clang -fsyntax-only -fstrict-flex-arrays=4 %s
int printf(const char *, ...);
struct Unknown { int n, a[]; };
struct Zero { int n, a[0]; };
struct One { int n, a[1]; };
struct Five { int n, a[5]; };
struct Nested { struct Five last; };
struct Middle { int a[1], n; };
struct Matrix { int n, a[3][1]; };
union Union { int a[1]; char c[3]; long l; };
struct One known;
#define SIZE(e) printf("%s: %ld %ld\n", #e, (long)__builtin_object_size(e, 0), (long)__builtin_object_size(e, 1))
#define MEMBER(type, member) SIZE(((type *)p)->member)
int main(int argc, char **p) {
  MEMBER(struct Unknown, a), MEMBER(struct Zero, a), MEMBER(struct One, a), MEMBER(struct Five, a);
  MEMBER(struct Nested, last.a), MEMBER(struct Middle, a), MEMBER(struct Matrix, a), MEMBER(struct Matrix, a[2]);
  MEMBER(struct Matrix, a[1]), MEMBER(union Union, a), MEMBER(union Union, c);
  SIZE(&((struct Five *)p)->a[2]), SIZE(((struct One *)p)->a + 1), SIZE(known.a);
}
