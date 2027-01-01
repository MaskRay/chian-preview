// Mangled names for macOS: Apple clang uses -fclang-abi-compat=6. They do not depend on the architecture.
// lamvil has tables of Left that nothing uses.
// RUN: clang++ --target=x86_64-apple-macosx15.2 -fclang-abi-compat=6 -std=c++20 -w -c %s -o %t.ref.o
// RUN: llvm-nm -j --defined-only %t.ref.o | grep __Z | sort > %t.ref
// RUN: lamvil++ --target=arm64-apple-macosx15.2 -fno-clang -std=c++20 -w -c %s -o %t.o
// RUN: llvm-nm -j --defined-only %t.o | grep __Z | grep -v __ZT[TV]N1n4Left | sort | diff %t.ref -
template <class T, int N> struct Array {
  template <int M> static int get(T);
};
template <class T, T... N> struct Values {};
template <int N, class T> int number(T);
constexpr int size = 7;
int array[3];

// Conversions and template arguments in expressions.
template <class T> void writtenArgs(T t, decltype(number<3>(t)) *, decltype(Array<T, 1>::template get<size>(t)) *) {}
template <class T> void valuesOf(Values<T, 1, 2>, Array<T, 3>, Values<int, 3>) {}
template <const int *P> void pointer() {}
template <const int (&R)[3]> void reference() {}
template <class T> void alignment(T, char (*)[__alignof__(T)]) {}

// Dependent names.
struct Scope {
  template <class> struct Inner {
    using type = int;
  };
  using Own = Scope;
  using type = int;
};
template <class T> void names(typename T::Own::type, typename T::Own::type *, typename T::Own) {}
template <class T>
void templates(typename T::template Inner<int>::type, typename T::template Inner<int>, typename T::template Inner<T>) {}

// Placeholder types, constraints and the declarations of parameters.
template <class T> concept Any = true;
template <class T> auto sameResult(T) { return [](T, auto x) { return x; }; }
template <Any T> Any auto constrained(T) requires Any<T *> { return 1; }
template <class> struct Box {};
template <auto N, template <class...> class T> void parameters(T<int>) {}
template <class T> void valueOf(T, char (*)[Any<T> + 1]) {}
template <class T> struct FriendTemplate {
  template <class U> friend void friendOf(FriendTemplate, U) requires Any<T> {}
};

// Lambdas in variables and members.
template <class T> void use(T) {}
inline auto variable = [](auto x) { return x; };
template <class T> inline auto variable_template = [](T) {};
inline auto outer = [] { return [] {}; };
namespace n {
inline auto variable = [] {};
}
struct Members {
  inline static auto member = [] {};
};
template <class T> struct MemberTemplate {
  inline static auto member = [](T) {};
};

// A construction vtable.
struct Base {
  virtual void f();
};
namespace n {
template <class T> struct Left : virtual Base {};
template <class T> struct Derived : Left<T>, Left<T *> {
  Derived() {}
};
}

void test() {
  writtenArgs(1, 0, 0), valuesOf<int>({}, {}, {});
  pointer<array>(), pointer<array + 1>(), reference<array>();
  alignment(1, 0);
  names<Scope>(1, 0, {}), templates<Scope>(1, {}, {});
  sameResult(1)(1, 'a');
  constrained(1), parameters<1>(Box<int>()), valueOf(1, 0);
  friendOf(FriendTemplate<int>(), 1);
  use(variable), use(variable_template<int>), use(outer), use(outer()), use(n::variable);
  use(Members::member), use(MemberTemplate<int>::member);
  n::Derived<int> derived;
}
