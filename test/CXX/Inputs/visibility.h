#pragma GCC system_header
// A declaration that is read later keeps the visibility of its namespace, also behind a parse that is taken back, as
// that of "A<T> >" is.
namespace in_header __attribute__((visibility("default"))) {
template <class T> struct A {};
template <class T, class U = A<T> > struct V {
  void f() {}
};
}
