// RUN: %S/Inputs/compare.sh %s %t output
// Null pointers to data members are -1. Zero-initialization of a base class subobject leaves its virtual base alone,
// which is not where a complete object of the base class has it.
extern "C" int printf(const char *, ...);
extern "C" void *memset(void *, int, __SIZE_TYPE__);
inline void *operator new(__SIZE_TYPE__, void *p) noexcept { return p; }
struct Target {
  int a, b;
};
struct Virtual {
  int i;
  int Target::*p;
  Virtual() = default;
  Virtual(int i) : i(i), p(&Target::b) {}
};
struct Base : virtual Virtual {
  int e;
};
struct Derived : virtual Virtual, Base {
  int x, y;
};
struct Initializing : virtual Virtual, Base {
  int x, y;
  Initializing() : Virtual(5), Base(), x(1), y(2) {}
};
Derived global;
template <class T> T *fresh() {
  alignas(T) static unsigned char memory[sizeof(T)];
  memset(memory, 0x77, sizeof(T));
  return reinterpret_cast<T *>(memory);
}
int main() {
  const Derived *d = new ((void *)fresh<Derived>()) Derived();
  printf("%d %d %d %d %d\n", d->i, d->p == nullptr, d->e, d->x, d->y);
  printf("%d %d %d %d %d\n", global.i, global.p == nullptr, global.e, global.x, global.y);
  const Initializing *i = new ((void *)fresh<Initializing>()) Initializing;
  printf("%d %d %d %d %d\n", i->i, i->p == &Target::b, i->e, i->x, i->y);
}
