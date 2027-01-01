// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// operator delete that calls the destructor itself, also through a virtual destructor and for derived classes
#include <new>
extern "C" int printf(const char *, ...);
// Only a member is a destroying operator delete.
void operator delete(void *, std::destroying_delete_t) { printf("placement "); }
struct Plain {
  int i = 1;
  ~Plain() { printf("~Plain "); }
  void operator delete(Plain *p, std::destroying_delete_t) {
    printf("Plain %d ", p->i);
    p->~Plain();
    ::operator delete(p);
  }
};
struct First {
  int j = 7;
};
// The pointer is that to the base.
struct Second : First, Plain {
  void *operator new(std::size_t n) { return ::operator new(n); }
  void operator delete(Second *p, std::destroying_delete_t, std::size_t n) {
    printf("Second %d %d ", p->j, int(n));
    p->~Second();
    ::operator delete(p);
  }
};
struct Virtual {
  int i = 2;
  virtual ~Virtual() { printf("~Virtual "); }
  void operator delete(Virtual *p, std::destroying_delete_t, std::size_t n) {
    printf("Virtual %d %d ", p->i, int(n));
    void *whole = dynamic_cast<void *>(p);
    p->~Virtual();
    ::operator delete(whole);
  }
};
struct Derived : First, Virtual {
  ~Derived() { printf("~Derived "); }
};
struct OfVirtualBase final : virtual Virtual {
  int k = 3;
  ~OfVirtualBase() { printf("~OfVirtualBase "); }
};
struct alignas(64) Aligned {
  ~Aligned() noexcept(false) { throw 5; }
  void operator delete(Aligned *p, std::destroying_delete_t, std::size_t n, std::align_val_t a) noexcept(false) {
    printf("Aligned %d %d ", int(n), int(a));
    struct Free {
      Aligned *p;
      ~Free() { ::operator delete(p, std::align_val_t(64)); }
    } last{p};
    p->~Aligned();
  }
};
void destroy(Virtual *p) { delete p; }
int main() {
  delete new Plain;
  delete new First;
  delete new const Second;
  delete new Virtual;
  delete new Derived;
  delete new OfVirtualBase;
  destroy(new Derived);
  destroy(new OfVirtualBase);
  delete[] new Plain[2];
  ::delete new Plain;
  Plain *none = nullptr;
  delete none;
  try {
    delete new Aligned;
  } catch (int i) {
    printf("caught %d\n", i);
  }
}
