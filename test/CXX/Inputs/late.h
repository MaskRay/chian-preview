#pragma GCC system_header
int pick(long);
int later(int, int = pick(1));
inline int late() { return pick(1) * 10 + later(0); }
int pick(int);
struct later_tag { int x; };
// Defined without a use.
template <class T> int specialized(T) { return 1; }
template <> int specialized(long) { return 2; }
template <class T> int specialized_variable = 1;
template <> int specialized_variable<long> = 2;
template <class T> struct Specialized { static int variable; int function(); };
template <> int Specialized<long>::variable = 3;
template <> int Specialized<long>::function() { return 4; }
extern const int constant = 5;
// Nothing names the class behind the definition of its destructor, which makes that inline.
struct Pointer {
  int *p = nullptr;
  ~Pointer();
};
struct Holder {
  Pointer p;
  virtual ~Holder();
};
inline Pointer::~Pointer() { delete p; }
// Emitting g reads the specialization of f, which the virtual table has used by then.
struct Interface {
  virtual int f() const = 0;
};
template <class T> struct Special : Interface {
  int f() const { return 5; }
  virtual int g() const { return 6; }
};
template <> inline int Special<char>::g() const { return 7; }
template <class T> struct Named : Special<T> {
  Named(int) {}
};
template <> inline int Special<char>::f() const { return 8; }
// The key functions are defined behind the header. The second is virtual by the base.
struct Keyed { virtual int f(); };
struct Overrides : Keyed { int f(); };
// An explicit specialization is no template.
template <class T> struct Table {};
template <> struct Table<int> { virtual int f(); };
struct Defaulted { virtual ~Defaulted(); };
// Also defined here, where nothing needs the class.
struct Behind { virtual int behind(); };
inline int Behind::behind() { return 3; }
