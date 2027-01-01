// Type traits: clang must accept the same assertions.
// RUN: clang++ -std=c++20 -w -fsyntax-only %s
// RUN: lamvil -fno-clang -std=c++20 -w -c %s -o %t.o
#define YES(...) static_assert(__VA_ARGS__, #__VA_ARGS__);
#define NO(...) static_assert(!__VA_ARGS__, #__VA_ARGS__);
#define SAME(...) static_assert(__is_same(__VA_ARGS__), #__VA_ARGS__);
typedef float Vector __attribute__((vector_size(16)));
YES(__is_trivially_copyable(Vector)) YES(__is_trivially_copyable(const Vector[2])) YES(__is_trivial(Vector)) YES(__is_pod(Vector)) YES(__is_standard_layout(Vector)) NO(__is_trivially_copyable(Vector &))
struct Loud { Loud &operator=(Loud &&) noexcept(false) = default; };
struct Plain { int i; char c; }; struct Tight { int i, j; }; struct Empty {}; class Private { int i; public: int j; }; union U { int i; float f; }; enum E { e }; enum class S : short { s }; enum L : unsigned long long { l };
struct Copies { Copies(const Copies &); Copies(int); ~Copies(); }; struct Moves { Moves(Moves &&) noexcept; Moves &operator=(Moves &&) noexcept; Moves() noexcept; }; struct Virtual { virtual ~Virtual(); virtual void f() = 0; }; struct Final final : Virtual { void f(); }; struct Derived : Tight {}; struct Both : Tight { int k; }; struct First : Empty { Empty e; };
struct Deleted { Deleted() = delete; ~Deleted() = delete; }; struct Throws { ~Throws() noexcept(false); }; struct Explicit { explicit Explicit(int); explicit operator bool() const; }; struct Converts { operator int() const; operator Plain &() const noexcept; }; struct Incomplete; struct Fixed { const Plain p; }; struct Assigns { int i; Assigns &operator=(const Assigns &); };
// Kinds.
YES(__is_void(const void)) NO(__is_void(int)) YES(__is_integral(char16_t)) YES(__is_same(__char16_t, char16_t)) YES(__is_integral(bool)) NO(__is_integral(E)) YES(__is_floating_point(const long double)) YES(__is_arithmetic(double)) YES(__is_fundamental(decltype(nullptr))) YES(__is_compound(E)) NO(__is_compound(void))
YES(__is_array(int[])) YES(__is_array(int[2])) YES(__is_bounded_array(int[2])) NO(__is_bounded_array(int[])) YES(__is_unbounded_array(int[])) YES(__is_pointer(int *const)) NO(__is_pointer(decltype(nullptr))) YES(__is_lvalue_reference(int &)) YES(__is_rvalue_reference(int &&)) YES(__is_reference(int &))
YES(__is_member_object_pointer(int Plain::*)) YES(__is_member_function_pointer(void (Virtual::*)())) NO(__is_member_object_pointer(void (Virtual::*)())) YES(__is_member_pointer(int U::*)) YES(__is_enum(S)) YES(__is_union(U)) YES(__is_class(Plain)) NO(__is_class(U)) YES(__is_function(int(int))) NO(__is_function(int (*)())) YES(__is_object(int[])) NO(__is_object(int &)) YES(__is_scalar(S)) YES(__is_scalar(int Plain::*)) NO(__is_scalar(Plain))
YES(__is_const(const int)) YES(__is_const(const int[3])) NO(__is_const(const int *)) YES(__is_volatile(const volatile int)) YES(__is_signed(double)) YES(__is_signed(char)) NO(__is_signed(E)) YES(__is_unsigned(unsigned)) NO(__is_unsigned(S)) YES(__array_rank(int[][2][3]) == 3) YES(__array_extent(int[4][5], 1) == 5) YES(__array_extent(int[], 0) == 0)
// Classes.
YES(__is_trivial(Plain)) NO(__is_trivial(Copies)) YES(__is_trivially_copyable(U)) NO(__is_trivially_copyable(Moves)) NO(__is_trivially_copyable(Fixed)) NO(__is_assignable(Fixed &, Fixed)) NO(__is_trivially_copyable(Virtual)) YES(__is_standard_layout(Plain)) NO(__is_standard_layout(Private)) YES(__is_standard_layout(Derived)) NO(__is_standard_layout(Both)) NO(__is_standard_layout(First)) NO(__is_standard_layout(Final)) YES(__is_pod(Tight)) NO(__is_pod(Copies)) YES(__is_literal_type(int &)) YES(__is_literal_type(Plain))
YES(__is_empty(Empty)) NO(__is_empty(Plain)) NO(__is_empty(int)) YES(__is_polymorphic(Final)) YES(__is_abstract(Virtual)) NO(__is_abstract(Final)) YES(__is_final(Final)) YES(__is_aggregate(Both)) YES(__is_aggregate(int[2])) NO(__is_aggregate(Private)) NO(__is_aggregate(Copies)) YES(__has_virtual_destructor(Final)) NO(__has_virtual_destructor(Copies))
// Inherited constructors make no aggregate, also where there is nothing but a move constructor to inherit.
struct OnlyMoves { OnlyMoves(OnlyMoves &&); }; struct Heir : OnlyMoves { using OnlyMoves::OnlyMoves; }; struct OnlyCopies { OnlyCopies(const OnlyCopies &) = default; }; struct Heir2 : OnlyCopies { using OnlyCopies::OnlyCopies; };
NO(__is_aggregate(Heir)) NO(__is_aggregate(Heir2))
// A base or member is an lvalue, which a trivial operator=() && cannot be assigned to.
struct Rvalues { Rvalues &operator=(const Rvalues &) && = default; }; struct RvalueBase : Rvalues {}; struct RvalueMember { Rvalues m; };
NO(__is_assignable(RvalueBase &, const RvalueBase &)) NO(__is_assignable(RvalueMember &, const RvalueMember &)) NO(__is_trivially_assignable(RvalueBase &, RvalueBase)) YES(__is_assignable(Rvalues &&, const Rvalues &))
// The implicit copy of a class takes no const source where a part has only copies that take none, here one for rvalues.
struct RvalueCopy { RvalueCopy &operator=(RvalueCopy &) &&; }; struct OfRvalueCopy : RvalueCopy { template <class U> OfRvalueCopy &operator=(U &&); };
NO(__is_assignable(OfRvalueCopy &, OfRvalueCopy &)) YES(__is_assignable(OfRvalueCopy &, const OfRvalueCopy &))
// For an xvalue, operator=(A) is as good as operator=(A &&): the implicit move assignment is deleted.
struct ByValue { ByValue &operator=(ByValue) = delete; ByValue &operator=(ByValue &&); }; struct OfByValue { ByValue m; };
NO(__is_assignable(OfByValue &, OfByValue &&)) NO(__is_assignable(ByValue &, ByValue &&))
struct RvalueByValue { RvalueByValue &operator=(RvalueByValue) &&; RvalueByValue &operator=(RvalueByValue &&); };
struct OfRvalueByValue { RvalueByValue m; };
YES(__is_assignable(OfRvalueByValue &, OfRvalueByValue &&))
// An explicit X(const X &) is deleted where the implicit one takes X &, also if a template could copy a const object.
struct NonConstCopy {
  NonConstCopy(); NonConstCopy(NonConstCopy &); template <class... A> explicit NonConstCopy(A &&...);
  NonConstCopy &operator=(NonConstCopy &); template <class U> NonConstCopy &operator=(const U &);
};
struct ConstOfBase : NonConstCopy { ConstOfBase(); ConstOfBase(const ConstOfBase &) = default; };
struct ConstOfMember { mutable NonConstCopy m; ConstOfMember(const ConstOfMember &) = default; ConstOfMember &operator=(const ConstOfMember &) = default; };
NO(__is_constructible(ConstOfBase, const ConstOfBase &)) NO(__is_constructible(ConstOfMember, const ConstOfMember &)) NO(__is_assignable(ConstOfMember &, const ConstOfMember &))
// A using-declaration of a base that a member has twice: the assignment of the class is declared, but is not trivial.
struct Once { int x; }; struct Again : Once {}; struct Twice : Once, Again { Twice &operator=(const Twice &) &&; using Once::operator=; };
struct OfTwice { Twice m; };
YES(__is_assignable(OfTwice &, OfTwice &)) NO(__is_trivially_assignable(OfTwice &, OfTwice &)) NO(__is_trivially_copyable(OfTwice))
// A member fills the tail padding of a base or of another member.
struct Loose { private: int i; public: char c; }; struct Fills : Loose { char d[3]; }; struct Gap : Loose { short s; }; struct Overlaps { [[no_unique_address]] Loose p; char d[3]; };
YES(__has_unique_object_representations(Fills)) YES(__has_unique_object_representations(Overlaps)) YES(__has_unique_object_representations(Fills[2])) NO(__has_unique_object_representations(Loose)) NO(__has_unique_object_representations(Gap))
YES(__has_unique_object_representations(Tight)) NO(__has_unique_object_representations(Plain)) NO(__has_unique_object_representations(U)) NO(__has_unique_object_representations(float)) YES(__has_unique_object_representations(int[2])) YES(__has_unique_object_representations(Both)) YES(__is_base_of(Tight, Both)) YES(__is_base_of(Tight, const Tight)) NO(__is_base_of(int, int)) NO(__is_base_of(Both, Tight)) YES(__is_same(int, signed)) NO(__is_same(int, const int))
YES(__is_destructible(Copies)) NO(__is_destructible(Deleted)) YES(__is_destructible(int &)) NO(__is_destructible(void)) NO(__is_destructible(int[])) YES(__is_destructible(Plain[2])) NO(__is_nothrow_destructible(Throws)) YES(__is_nothrow_destructible(Copies)) YES(__is_trivially_destructible(U)) NO(__is_trivially_destructible(Copies))
// Construction, assignment and conversion.
YES(__is_constructible(int)) YES(__is_constructible(int, double)) NO(__is_constructible(int, int, int)) NO(__is_constructible(int, Plain)) NO(__is_constructible(int *, int)) YES(__is_constructible(Copies, int)) NO(__is_constructible(Copies)) YES(__is_constructible(Copies, const Copies &)) NO(__is_constructible(Moves, const Moves &)) YES(__is_constructible(Moves, Moves)) NO(__is_constructible(Virtual)) NO(__is_constructible(Deleted)) NO(__is_constructible(void)) NO(__is_constructible(int &, int)) YES(__is_constructible(int &, int &)) YES(__is_constructible(int &&, int)) YES(__is_constructible(const int &, int)) NO(__is_constructible(int &)) YES(__is_constructible(Explicit, int)) YES(__is_constructible(bool, Explicit)) YES(__is_constructible(int[2])) NO(__is_constructible(int[])) NO(__is_constructible(int()))
YES(__is_nothrow_constructible(int, long)) NO(__is_nothrow_constructible(Copies, int)) YES(__is_nothrow_constructible(Moves)) YES(__is_nothrow_constructible(Moves, Moves)) NO(__is_nothrow_constructible(Throws)) YES(__is_trivially_constructible(Plain)) YES(__is_trivially_constructible(Plain, const Plain &)) NO(__is_trivially_constructible(Moves)) NO(__is_trivially_constructible(Copies, Copies &)) YES(__is_trivially_constructible(int, int &))
YES(__is_assignable(int &, int)) NO(__is_assignable(int, int)) NO(__is_assignable(const int &, int)) YES(__is_assignable(Plain &, Plain)) YES(__is_assignable(Moves &, Moves)) NO(__is_assignable(Moves &, Moves &)) YES(__is_nothrow_assignable(Moves &, Moves)) NO(__is_nothrow_assignable(Loud &, Loud)) YES(__is_trivially_assignable(Loud &, Loud)) YES(__is_trivially_assignable(Plain &, const Plain &)) NO(__is_trivially_assignable(Moves &, Moves)) NO(__is_assignable(int &, Plain)) NO(__is_assignable(int &, void))
YES(__is_convertible(int, double)) YES(__is_convertible(int, Copies)) NO(__is_convertible(int, Explicit)) NO(__is_convertible(Explicit, bool)) YES(__is_convertible(Converts, int)) YES(__is_convertible(Converts, long)) YES(__is_convertible(Final *, Virtual *)) NO(__is_convertible(Virtual *, Final *)) YES(__is_convertible(void, void)) NO(__is_convertible(int, void)) NO(__is_convertible(int, int[1])) YES(__is_convertible(int (&)[2], int *)) YES(__is_convertible(int(), int (*)())) NO(__is_nothrow_convertible(Converts, int)) YES(__is_nothrow_convertible(Converts, Plain &)) NO(__is_convertible(const int *, int *))
// Types.
SAME(__remove_const(const volatile int), volatile int) SAME(__remove_cv(const volatile int), int) SAME(__remove_cv(const int[2]), int[2]) SAME(__remove_volatile(volatile int), int) SAME(__remove_const(const volatile int[3]), volatile int[3]) SAME(__remove_reference_t(int &&), int) SAME(__remove_cvref(const int &), int) SAME(__remove_pointer(int *const), int) SAME(__remove_extent(int[2][3]), int[3]) SAME(__remove_all_extents(const int[2][3]), const int)
SAME(__add_pointer(int &), int *) SAME(__add_pointer(void), void *) SAME(__add_pointer(int() const), int() const) SAME(__add_lvalue_reference(int &&), int &) SAME(__add_lvalue_reference(void), void) SAME(__add_rvalue_reference(int), int &&) SAME(__add_rvalue_reference(int &), int &) SAME(__decay(int[2]), int *) SAME(__decay(int()), int (*)()) SAME(__decay(const int &), int) SAME(__make_unsigned(const int), const unsigned) SAME(__make_signed(S), short) SAME(__make_signed(L), long) SAME(__make_unsigned(char), unsigned char) SAME(__make_signed(wchar_t), int) SAME(__underlying_type(S), short) SAME(__underlying_type(E), unsigned)
using Size = decltype(__array_rank(int)); SAME(Size, unsigned long) void use() { __remove_cv(const int) i = 1; i = 2; int size = sizeof(__add_pointer(char)); for (__decay(int &) k = 0; k < 2; ++k) i += k; }
void captures() { const Plain p{}; Fixed f{}; Assigns a{}; const Assigns b{}; auto l = [=] { return p.i; }; auto m = [=] { return f.p.i; }; auto n = [=] { return a.i; }; auto o = [=] { return b.i; }; YES(__is_trivially_copyable(decltype(l))) YES(__is_trivially_copyable(decltype(m))) NO(__is_trivially_copyable(decltype(n))) NO(__is_trivially_copyable(decltype(o))) }
// The size without the padding at the end.
struct Padded { Padded(); int i; char c; }; struct Longer : Padded { char d; }; YES(__datasizeof(Padded) == 5) YES(__datasizeof(Longer) == 6) YES(__datasizeof(int[3]) == 12) SAME(decltype(__datasizeof(Padded)), unsigned long)
// How many names a structured binding needs. A tuple may be incomplete and needs no tuple_element.
namespace std { template <class T> struct tuple_size; } struct Three; template <> struct std::tuple_size<Three> { enum { value = 3 }; };
#define SIZE __builtin_structured_binding_size
YES(SIZE(Tight) == 2) YES(SIZE(const Derived) == 2) YES(SIZE(Empty) == 0) YES(SIZE(int[7][2]) == 7) YES(SIZE(_Complex float) == 2) YES(SIZE(Three) == 3) YES(SIZE(const Three) == 3) SAME(decltype(SIZE(Tight)), unsigned long)
template <class T> concept CanBind = requires { SIZE(T); }; NO(CanBind<Tight &>) NO(CanBind<int>) NO(CanBind<int[]>) NO(CanBind<U>) NO(CanBind<Private>) NO(CanBind<Both>) NO(CanBind<Incomplete>) NO(CanBind<void>)
// The order of the names in type_info, but qualifiers count.
namespace std { struct strong_ordering { signed char value; static const strong_ordering less, equal, greater; }; constexpr strong_ordering strong_ordering::less{-1}, strong_ordering::equal{0}, strong_ordering::greater{1}; } template <class T, class U> constexpr int order = __builtin_type_order(T, U).value; template <class...> struct List;
YES(order<int, int> == 0) YES(order<int, long> == -1) YES(order<long, int> == 1) YES(order<int, const int> == 1) YES(order<Plain, int> == -1) YES(order<List<int>, List<long>> == -1) YES(order<List<>, List<>> == 0) SAME(decltype(__builtin_type_order(int, int)), std::strong_ordering)
// A member without a size shares its address with a base wherever it is.
struct EmptyLater { char c; [[no_unique_address]] Empty e; }; struct WithBase : Empty { EmptyLater m; }; struct WithBoth : Empty { char c; EmptyLater m; };
YES(__is_standard_layout(EmptyLater)) NO(__is_standard_layout(WithBase)) YES(__is_standard_layout(WithBoth))

// Aggregates that are initialized from the values in parentheses.
namespace aggregates {
struct Convertible { operator int() const noexcept; };
struct Initializer { int i; int j = 2, size = sizeof(new int); };
struct Member { Initializer first; int &&reference; };
struct Destroyed { ~Destroyed(); int i; };
struct Constructed { Constructed(int) noexcept; Constructed(); int i; };
struct Holder { int i; Constructed c; };
YES(__is_trivially_constructible(Initializer, int, long)) YES(__is_trivially_constructible(Member, Initializer, int))
YES(__is_trivially_constructible(Convertible[2], Convertible)) NO(__is_trivially_constructible(Initializer, Convertible))
NO(__is_trivially_constructible(Destroyed, int)) NO(__is_trivially_constructible(Destroyed[2], Destroyed))
NO(__is_trivially_constructible(Holder, int, int)) YES(__is_trivially_constructible(Holder, int, Constructed))
#ifdef __lamvil__
// The initializers of members and the constructors of the other elements are called, too. clang does not count them.
int call() noexcept;
struct Call { int i; int j = call(); };
struct Allocation { int i; int *p = new int; };
NO(__is_trivially_constructible(Call, int)) YES(__is_trivially_constructible(Call, int, int))
NO(__is_trivially_constructible(Allocation, int)) NO(__is_trivially_constructible(Constructed[2], Constructed))
#endif
} // namespace aggregates
union Later;
NO(__is_empty(Later)) NO(__is_polymorphic(Later)) NO(__is_abstract(Later))
