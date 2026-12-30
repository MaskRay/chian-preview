// Operators, conversions and initial values of members, against clang.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
class String {
  char buf[16]; int len;
public:
  String(const char *s = "") : len(0) { while (s[len]) { buf[len] = s[len]; ++len; } buf[len] = 0; }
  explicit String(int n) : String() { for (int i = 0; i < n; ++i) *this += 'x'; }
  String &operator+=(char c) { buf[len++] = c; buf[len] = 0; return *this; }
  String &operator+=(const String &o);
  char &operator[](int i) { return buf[i]; }
  char operator[](int i) const { return buf[i] ^ 32; }
  const char *c_str() const;
  int size() const { return len; }
  explicit operator bool() const { return len != 0; }
  bool operator==(const String &o) const { if (len != o.len) return false; for (int i = 0; i < len; ++i) if (buf[i] != o.buf[i]) return false; return true; }
  int operator()(int a, int b = 4) const { return a * b + len; }
  String operator-() const { String r; for (int i = len; i--;) r += buf[i]; return r; }
  String &operator++() { return *this += '+'; }
  String operator++(int) { String r = *this; ++*this; return r; }
  friend String operator+(String a, const String &b) { a += b; return a; }
  friend int length(const String &s);
};
int length(const String &s) { return s.len; }
String &String::operator+=(const String &o) { for (int i = 0; i < o.len; ++i) *this += o.buf[i]; return *this; }
const char *String::c_str() const { return buf; }
struct Ptr { String *p; String *operator->() const { return p; } String &operator*() const { return *p; } };
struct Num { int v; operator int() const { return v; } };
struct Member { String a, b = "dflt"; int n = 5; int m; Member() : m(n + 1) {} };
struct Agg { String s; int i; String t = "tail"; };
int main() {
  String a = "ab", b("cd");
  String c = a + b + "ef";
  printf("%s %d %d\n", c.c_str(), c.size(), length(c));
  c[0] = 'Z';
  const String &k = c;
  printf("%c %c\n", c[0], k[1]);
  if (a) printf("yes\n");
  if (!String()) printf("empty\n");
  printf("%d %d\n", a == "ab", a == b);
  printf("%d %d\n", a(3), a(3, 5));
  printf("%s\n", (-c).c_str());
  String d = c++;
  printf("%s %s\n", d.c_str(), c.c_str());
  Ptr p = {&a};
  printf("%s %d\n", p->c_str(), (*p).size());
  Num n = {5};
  printf("%d %d %d\n", n + 1, n * n, n == 5);
  switch (n) { case 5: printf("five\n"); }
  Member m; printf("[%s] %s %d %d\n", m.a.c_str(), m.b.c_str(), m.n, m.m);
  Member m2 = m; m2 = m; printf("%s\n", m2.b.c_str());
  Agg g = {"one", 2}; Agg h{"x"}; Agg z[2] = {{"q", 1, "r"}};
  printf("%s %d %s %s %d %s %s %s\n", g.s.c_str(), g.i, g.t.c_str(), h.s.c_str(), h.i, h.t.c_str(), z[0].t.c_str(), z[1].t.c_str());
  String e(3); printf("%s\n", e.c_str());
}
