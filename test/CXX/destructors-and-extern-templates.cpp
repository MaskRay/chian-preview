// The construction vtable of a stream in its File names the deleting destructor of the stream and thunks. "extern
// template" says that another file has them, but not if the destructor is implicit or defaulted in the class.
// RUN: clang++ -w -c %s -o %t.o && nm %t.o | cut -c18- | grep 'D[012]Ev' | grep -v File | sort > %t.names
// RUN: lamvil++ -fno-clang -w -c %s -o %t.o && nm %t.o | cut -c18- | grep 'D[012]Ev' | grep -v File | sort | diff %t.names -
struct Ios {
  virtual ~Ios();
  long l;
};
template <class T> struct Implicit : virtual Ios { virtual void f(); };
template <class T> struct InClass : virtual Ios {
  virtual ~InClass() = default;
  virtual void f();
};
template <class T> struct Later : virtual Ios {
  virtual ~Later();
  virtual void f();
};
template <class T> inline Later<T>::~Later() = default;
extern template struct Implicit<int>;
extern template struct InClass<int>;
extern template struct Later<int>;
template <class T> struct File : T {
  File() {}
  long l;
};
File<Implicit<int>> implicit;
File<InClass<int>> in_class;
File<Later<int>> later;
