//===- Type.h - The types of the source -------------------------*- C++ -*-===//
#pragma once

#include "Lex/Token.h"
#include "Support/CallConv.h"
#include "Support/Triple.h"
#include <functional>

namespace lamvil::hir {
struct Type;
struct Record;
struct Enum;
struct Variable;
struct Decl;

enum class TypeKind : uint8_t {
  Void,
  Bool,
  // C++: types of their own.
  Char8,
  Char16,
  Char32,
  WChar,
  Char,
  SChar,
  UChar,
  Short,
  UShort,
  Int,
  UInt,
  Long,
  ULong,
  LongLong,
  ULongLong,
  Int128,
  UInt128,
  // _BitInt(count).
  BitInt,
  Float16,
  // __fp16: float in arithmetic.
  Half,
  Float,
  Double,
  // `long double` where it has the format of `double`: TypeTable gives it for LongDouble.
  LongDouble64,
  LongDouble,
  Float128,
  // Values are only copied. MFloat8: __mfp8.
  BFloat16,
  MFloat8,
  NullPtr,
  // The type that an initializer gives; Decltype: as decltype(auto) does. decl: the concept in front, or null; args:
  // those of the concept.
  Auto,
  DecltypeAuto,
  // Of expressions that get a type only where they are used: names of functions, and lists in braces.
  Overload,
  BracedList,
  // Of an expression in a template that is not instantiated.
  Dependent,
  Complex,
  Vector,
  Pointer,
  LValueReference,
  RValueReference,
  // To a member of the class params[0].
  MemberPointer,
  Array,
  Function,
  Record,
  Enum,
  Atomic,
  // A type with an alignment or aliasing of its own, as attributes of typedefs make it.
  Attributed,
  // Only in signatures of templates.
  // count: depth << 32 | index. is_variadic: a pack.
  TemplateParam,
  // decl: the template, args.
  TemplateId,
  // element::name, with args if it is a template.
  DependentName,
  // A type that depends on parameters in another way: name is its text.
  DependentTokens,
  PackExpansion,
};

// Who can name something: linkage as the arguments of templates and enclosing scopes make it.
enum class NameReach : uint8_t { Unknown, File, Program };

// A type with its qualifiers. "->" sees the canonical type: without Attributed at any level.
class QualType {
  uintptr_t bits = 0;

public:
  enum : unsigned { Const = 1, Volatile = 2, Restrict = 4, Mask = 7 };
  QualType() = default;
  QualType(const Type *t, unsigned quals = 0) : bits(reinterpret_cast<uintptr_t>(t) | quals) {}
  const Type *raw() const { return reinterpret_cast<const Type *>(bits & ~uintptr_t(Mask)); }
  unsigned quals() const { return bits & Mask; }
  bool isConst() const { return bits & Const; }
  bool isVolatile() const { return bits & Volatile; }
  QualType unqualified() const { return raw(); }
  // Of an array use TypeTable::qualified: the qualifiers are those of the elements.
  QualType with(unsigned quals) const { return {raw(), this->quals() | quals}; }
  uintptr_t opaque() const { return bits; }
  explicit operator bool() const { return bits; }
  bool operator==(const QualType &) const = default;
  inline const Type *operator->() const;
  // What it points to or consists of, with the attributes of that type.
  inline QualType element() const;
  // Of a function. Before C++17 the canonical type does not have it.
  inline bool isNoexcept() const;
};

struct Type;

// An argument of a template.
struct TemplateArg {
  enum Kind : uint8_t {
    None,
    // Of a concept: it makes no sense. An atomic constraint that names it is not satisfied.
    Invalid,
    Type,
    // value, of the type.
    Integer,
    // The address of the entity decl + value, or it as an object of reference type.
    Address,
    // The object that is a constant with this type: a variable that nothing else is.
    Object,
    // A template: decl.
    Template,
    // pack[0] to pack[count - 1].
    Pack,
    // An expression that depends on parameters: its text, where they have numbers instead of names.
    Tokens,
    // All explicit arguments of a call of several templates, trees[0] to trees[count - 1], see Templates::explicitArgs.
    Trees,
  } kind = None;
  // Tokens or a Type that is followed by an ellipsis.
  bool is_expansion = false;
  // From the default argument of the parameter: names of types leave it out.
  bool is_defaulted = false;
  // The type is the name of a class template inside of it, which stands for the template, too.
  bool is_injected_name = false;
  // Of a pack. Tokens: 1 if it is the name of a pack.
  uint32_t count = 0;
  QualType type = {};
  const Decl *decl = nullptr;
  union {
    __int128 value = 0;
    const TemplateArg *pack;
    const void *trees;
    struct {
      const Identifier *text;
      // The number + 1 of the parameter if it is only that; otherwise 0.
      uint64_t param;
    };
  };

  static TemplateArg ofType(QualType t) {
    TemplateArg a;
    a.kind = Type, a.type = t;
    return a;
  }
  static TemplateArg ofInteger(QualType t, __int128 v) {
    TemplateArg a;
    a.kind = Integer, a.type = t, a.value = v;
    return a;
  }
  static TemplateArg ofTemplate(const Decl *d) {
    TemplateArg a;
    a.kind = Template, a.decl = d;
    return a;
  }
  std::span<const TemplateArg> elements() const { return {pack, count}; }
  bool isDependent() const;
  bool operator==(const TemplateArg &other) const;
};
uint64_t hashOf(std::span<const TemplateArg> args);

std::string_view nameOf(CallConv convention);
// Of a vector: attribute neon_vector_type, neon_polyvector_type.
enum class NeonKind : uint8_t { None, Vector, Poly };

struct Type {
  TypeKind kind = TypeKind::Void;
  // Function: has an ellipsis, and has a list of parameters.
  bool is_variadic = false, has_prototype = false;
  // Function: does not return.
  bool is_noreturn = false;
  // Of a function.
  CallConv convention = CallConv::Default;
  // Of a function, by the attribute nocf_check with -fcf-protection=branch: it has no endbr64, so indirect calls of it
  // are not checked.
  bool no_cf_check = false;
  // Function of C++: does not throw; the qualifiers of its object; 1 for &, 2 for &&.
  bool is_noexcept = false;
  uint8_t method_quals = 0, ref_qualifier = 0;
  // It has a part that only an instantiation of a template gives.
  bool is_dependent = false;
  // Array: the number of elements is not known, or is in size_variable.
  bool is_unbounded = false, is_variable = false;
  // Vector: that of OpenCL (ext_vector_type), with names for its elements and conversions from numbers.
  bool is_ext = false;
  // BitInt. Char: as with -funsigned-char; it is a type apart from "unsigned char" either way.
  bool is_unsigned = false;
  // Vector: a type of its own for arm_neon.h.
  NeonKind neon = NeonKind::None;
  // Attributed: accesses may alias those of any type.
  bool may_alias = false;
  // Attributed: in bytes; 0 if it is that of the element. Vector: 0 if it is the size. BitInt: in bytes.
  uint32_t align = 0;
  // Function, canonical.
  mutable NameReach name_reach = {};
  // Of a function, see hir::visibilityLimits; 0 if nobody has asked.
  mutable uint8_t visibility_limits = 0;
  // The result of hashOfType.
  uint32_t hash = 0;
  // Without Attributed at any level.
  const Type *canonical = nullptr;
  // Pointee, element, result or underlying type.
  QualType element = {};
  // Array, Vector: of elements. BitInt: of bits.
  uint64_t count = 0;
  std::span<const QualType> params = {};
  // Array, Vector, BitInt: `count` if it depends on parameters.
  std::span<const TemplateArg> args = {};
  union {
    Record *record = nullptr;
    Enum *enumeration;
    // The number of elements of a variable array.
    const Variable *size_variable;
    const Decl *decl;
    Identifier *name;
  };
  // DependentName: the class or enumeration if class templates themselves declare it.
  mutable const Decl *member = nullptr;
  // The type of pointers to it, if something has asked for that.
  mutable const Type *pointer = nullptr;

  bool isReference() const { return kind == TypeKind::LValueReference || kind == TypeKind::RValueReference; }
  bool isLValueReference() const { return kind == TypeKind::LValueReference; }
  bool isMemberPointer() const { return kind == TypeKind::MemberPointer; }
  bool isNullPtr() const { return kind == TypeKind::NullPtr; }
  bool isAuto() const { return kind == TypeKind::Auto || kind == TypeKind::DecltypeAuto; }
  bool isVoid() const { return kind == TypeKind::Void; }
  bool isPointer() const { return kind == TypeKind::Pointer; }
  bool isArray() const { return kind == TypeKind::Array; }
  bool isFunction() const { return kind == TypeKind::Function; }
  bool isRecord() const { return kind == TypeKind::Record; }
  bool isVector() const { return kind == TypeKind::Vector; }
  bool isComplex() const { return kind == TypeKind::Complex; }
  bool isEnum() const { return kind == TypeKind::Enum; }
  bool isBool() const { return kind == TypeKind::Bool; }
  bool isBitInt() const { return kind == TypeKind::BitInt; }
  // Not enumerations.
  bool isBuiltinInteger() const { return kind >= TypeKind::Bool && kind <= TypeKind::BitInt; }
  bool isInteger() const { return isBuiltinInteger() || isEnum(); }
  bool isFloat() const { return kind >= TypeKind::Float16 && kind <= TypeKind::Float128; }
  bool isReal() const { return isInteger() || isFloat(); }
  bool isArithmetic() const { return isReal() || isComplex(); }
  // Represented as an address.
  bool isPointerLike() const { return isPointer() || kind == TypeKind::NullPtr || isReference(); }
  bool isScalar() const {
    return isArithmetic() || kind == TypeKind::BFloat16 || kind == TypeKind::MFloat8 || isPointerLike() ||
           isMemberPointer();
  }
  // Values of it are in memory: records and arrays.
  bool isAggregate() const { return isRecord() || isArray(); }
};
static_assert(alignof(Type) == 8);

inline const Type *QualType::operator->() const { return raw()->canonical; }
inline QualType QualType::element() const {
  const Type *t = raw();
  while (t->kind == TypeKind::Attributed)
    t = t->element.raw();
  return t->element;
}

inline bool QualType::isNoexcept() const {
  const Type *t = raw();
  while (t->kind == TypeKind::Attributed)
    t = t->element.raw();
  return t->is_noexcept;
}

// Owns the types. Equal ones are one object, except records, enumerations and variable arrays.
class TypeTable {
  Arena &arena;
  const uint32_t max_vector_align, max_bit_int_align;
  // Open addressing; the size is a power of two.
  OwnedVec<Type *> table;
  uint32_t count = 0;
  Type builtins[unsigned(TypeKind::Dependent) + 1];

  const Type *unique(const Type &t);
  void grow();

public:
  // Since C++17 noexcept is a part of the type of a function.
  bool has_noexcept_types = true;
  // C23: whether two structures, unions or enumerations are declared in the same way. Without it they are never
  // compatible.
  std::function<bool(QualType, QualType)> is_same_tag;

  TypeTable(Arena &arena, const Triple &target, bool is_char_unsigned);

  QualType get(TypeKind builtin) const { return &builtins[unsigned(builtin)]; }
  // Returns the placeholder type `kind` with a concept in front: C<int> auto.
  QualType constrainedAuto(TypeKind kind, const Decl *constraint, std::span<const TemplateArg> args);
  QualType pointerTo(QualType t);
  // Collapses references to references.
  QualType referenceTo(QualType t, bool is_rvalue);
  QualType memberPointerTo(QualType member, QualType record);
  QualType complexOf(QualType t);
  QualType atomicOf(QualType t);
  QualType bitInt(uint64_t width, bool is_unsigned);
  QualType dependentBitInt(const TemplateArg &width, bool is_unsigned);
  QualType vectorOf(QualType element, uint64_t count, bool is_ext = false, NeonKind neon = NeonKind::None);
  // The type of a comparison of such vectors.
  QualType maskOf(QualType vector);
  QualType arrayOf(QualType element, uint64_t count);
  QualType unboundedArrayOf(QualType element);
  QualType variableArrayOf(QualType element, const Variable *count);
  QualType function(QualType result, std::span<const QualType> params, bool has_prototype, bool is_variadic,
                    bool is_noreturn = false);
  // The pointer, reference, pointer to member, atomic type, array or function `t` with another element.
  QualType withElement(QualType t, QualType element);
  // The function type `f` with another result and other parameters.
  QualType functionLike(QualType f, QualType result, std::span<const QualType> params);
  QualType withConvention(QualType f, CallConv convention);
  QualType withNoReturn(QualType f);
  QualType withoutCFCheck(QualType f);
  // The function type `f` with other properties that only C++ has.
  QualType method(QualType f, unsigned quals, unsigned ref_qualifier, bool is_noexcept);
  QualType withoutNoexcept(QualType t) {
    return t->isFunction() && t.isNoexcept() ? method(t, t->method_quals, t->ref_qualifier, false) : t;
  }
  QualType templateParam(unsigned depth, unsigned index, bool is_pack, Identifier *name);
  // `aliased`: the type that an alias template stands for if only its arguments depend on parameters.
  QualType templateId(const Decl *t, std::span<const TemplateArg> args, QualType aliased = {});
  QualType dependentName(QualType scope, Identifier *name, std::span<const TemplateArg> args);
  QualType dependentTokens(Identifier *text);
  QualType dependentArrayOf(QualType element, const TemplateArg &bound);
  QualType dependentVectorOf(QualType element, const TemplateArg &size, bool is_ext);
  QualType dependentNoexcept(QualType f, const TemplateArg &condition);
  QualType packExpansion(QualType pattern);
  QualType attributed(QualType t, uint32_t align, bool may_alias);
  QualType record(Record *r);
  QualType enumeration(Enum *e);
  QualType qualified(QualType t, unsigned quals);
  // The type without the qualifiers, for an array those of the elements.
  QualType unqualified(QualType t);

  QualType voidType() const { return get(TypeKind::Void); }
  QualType intType() const { return get(TypeKind::Int); }
  QualType charType() const { return get(TypeKind::Char); }
  QualType sizeType() const { return get(TypeKind::ULong); }
  // The integer type of that size in bytes.
  QualType integer(uint64_t size, bool is_signed) const;
  QualType corresponding(QualType t, bool is_signed);

  // The type of both declarations; null if they do not agree.
  QualType composite(QualType a, QualType b);
  // Without qualifiers at the top.
  bool areCompatible(QualType a, QualType b) { return bool(composite(a.unqualified(), b.unqualified())); }
};

bool isComplete(QualType t);
// An array whose size is not known before run time, at any level.
bool isVariable(QualType t);
// Variable arrays, or pointers to them.
bool isVariablyModified(QualType t);
// In bytes, of a complete type that is not variable. Functions and void: 1.
uint64_t sizeOf(QualType t);
uint32_t alignOf(QualType t);
// Integers: the bits of a value. Bool: 1.
unsigned widthOf(QualType t);
// The bits of the integer that has a value of `t` in a register: of a _BitInt, those of its object.
inline unsigned registerWidthOf(QualType t) { return t->isBitInt() ? 8 * sizeOf(t) : widthOf(t); }
bool isSigned(QualType t);
// The type of the innermost elements of an array, else `t`.
inline QualType elementOf(QualType t) {
  while (t->isArray())
    t = t.element();
  return t;
}
// Enumerations: the type that they are represented as.
QualType underlying(QualType t);
// As it is written in the source, for messages.
// As messages and __PRETTY_FUNCTION__ name it: in C++ "bool" and "int ()" instead of "_Bool" and "int (void)".
// `has_types`: as demanglers do, with the types of integers among the arguments of templates.
std::string print(QualType t, bool is_cxx, bool has_types = false);
// The declaration of `name`, as "int (*name)(char)".
std::string printDeclaration(QualType t, std::string name, bool is_cxx);
// What it prints for a type that is not known.
inline constexpr const char unknown_type[] = "<dependent type>";
std::string print(std::span<const TemplateArg> args, bool has_types = false);
// With the names of the scopes around it.
std::string qualifiedName(const Decl &d, bool has_types = false);
// "namespace 'N'" or the like.
std::string print(const struct DeclScope &scope);
// Cuts `v` to the width of the type and extends it as its sign says.
unsigned __int128 wrap(unsigned __int128 v, QualType t);
} // namespace lamvil::hir
