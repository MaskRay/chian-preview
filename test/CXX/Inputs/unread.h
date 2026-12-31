// Reading the class gives the enumeration a number, which must not be one that a lambda would get.
namespace other {
enum { Size };
template <int N> struct Sized {};
struct Unread : Sized<Size> {};
}

// A declaration behind a friend can name what the friend can. Only the complete class says that it has one.
namespace befriended {
class Key {
  enum class Secret { a };
  friend bool lower(Secret, Secret);
};
bool lower(Key::Secret, Key::Secret);
// The constructor of Hint is read before Hints is complete, and names a private type.
class Hints {
  enum Kind { width };
  struct Hint {
    Kind kind;
    Hint(Kind kind) : kind(kind) {}
    bool valid(unsigned);
  };
  Hint hint;
};
}
