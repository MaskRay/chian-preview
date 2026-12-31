// Reading the class gives the enumeration a number, which must not be one that a lambda would get.
namespace other {
enum { Size };
template <int N> struct Sized {};
struct Unread : Sized<Size> {};
}
