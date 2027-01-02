//===- Tree.h - What the source says, with its names bound ------*- C++ -*-===//
#pragma once

#include "HIR/Attributes.h"
#include "HIR/HIR.h"

namespace lamvil::front {
using hir::Access;
using hir::FunctionKind;
using hir::QualType;
using hir::Storage;
using hir::TypeKind;

struct Class;
struct ClassTree;
struct DeclTree;
struct EnumTree;
struct ExprTree;
struct FunctionTree;
struct LambdaTree;
struct NameTree;
struct ParamTree;
struct Scope;
struct StmtTree;
struct Symbol;
struct TemplateTree;
struct TypeTree;

// The template parameter lists that a tree depends on: bit d is the list at depth d. UsesFrame: the tree names a
// declaration in a function. A tree with the mask 0 means the same in every instance.
using DepthMask = uint32_t;
constexpr DepthMask UsesFrame = 1u << 31;
// The tree has an error that was reported. It is treated as dependent on unknown parameters.
constexpr DepthMask HasError = 1u << 30;
// The tree names a pack that it does not expand. Only the parser uses this bit.
constexpr DepthMask HasPack = 1u << 29;
inline DepthMask listAt(unsigned depth) { return 1u << (depth < 28 ? depth : 28); }
inline DepthMask listsBelow(unsigned depth) { return (1u << (depth < 29 ? depth : 29)) - 1; }

// The first and the last token of a tree, and the token that diagnostics point to (`at`). The indices are relative to
// the first token of the enclosing declaration at namespace scope (DeclTree::base), so an edit before that declaration
// does not change them.
struct Extent {
  uint32_t first = 0, last = 0, at = 0;
};

// A std::span of 12 bytes: most lists of trees are empty.
template <class T> class [[gnu::packed]] alignas(4) ShortSpan {
  T *first = nullptr;
  uint32_t count = 0;

public:
  ShortSpan() = default;
  ShortSpan(T *first, size_t count) : first(first), count(uint32_t(count)) {}
  template <class U> ShortSpan(std::span<U> s) : ShortSpan(s.data(), s.size()) {}
  operator std::span<T>() const { return {first, count}; }
  T *data() const { return first; }
  T *begin() const { return first; }
  T *end() const { return first + count; }
  size_t size() const { return count; }
  bool empty() const { return !count; }
  T &operator[](size_t i) const { return first[i]; }
  T &front() const { return first[0]; }
  T &back() const { return first[count - 1]; }
};

//===----------------------------------------------------------------------===//
// Names
//===----------------------------------------------------------------------===//

enum class SymbolKind : uint8_t {
  Namespace,
  Class,
  Enum,
  Enumerator,
  // typedef, and using X = T.
  Typedef,
  // A variable, static data member, structured binding or function parameter.
  Variable,
  Field,
  Function,
  // tree: a TemplateTree.
  Template,
  // Parameters of templates.
  TypeParam,
  ValueParam,
  TemplateParam,
  // using A::f. Names the declarations of Symbol::target(), or if A is dependent, those that lookup in the instance
  // finds.
  Using,
  // Declarations from different scopes: Symbol::set() has the newest one of each.
  Set,
  // A declaration with an error that was reported. Naming it fails without another message.
  Invalid,
};

// A declaration of a name.
struct Symbol {
  // Members that most symbols do not need.
  struct Rare {
    ShortSpan<Symbol *const> set;
    // Using: the symbol that is named, or null if the name is dependent. For a member of an anonymous union as seen
    // from the enclosing scope: the member, and in `through` the class that has it.
    Symbol *target = nullptr;
    ClassTree *through = nullptr;
    // Using: the class that has the target, or null if the target is no class member or the class is dependent.
    Class *target_class = nullptr;
    FunctionTree *function = nullptr;
  };

  SymbolKind kind;
  Access access = Access::Public;

private:
  // The active member of the union below.
  enum : uint8_t { HasFunction, HasMembers, HasRare } holds = HasFunction;

public:
  // Declared in a template: each instance has an entity of its own.
  bool is_templated : 1 = false;
  // Found only by argument-dependent lookup and by friend declarations, e.g. a function that only a friend declaration
  // has declared.
  bool is_hidden : 1 = false;
  // The injected-class-name.
  bool is_injected : 1 = false;
  // Declared in function(): `slot` is an index into the Frame. Otherwise `slot` of a class member is an index into
  // Class::slots.
  bool is_local : 1 = false;
  // A pack, such as a function parameter pack.
  bool is_pack : 1 = false;
  // A variable whose type or value has an error.
  bool is_broken : 1 = false;
  // The index in the class, the Frame or the template parameter list.
  uint32_t slot = 0;
  // The number of enclosing template parameter lists. For a template parameter, its own list does not count.
  uint32_t depth = 0;
  // Larger for later declarations. Compared with NameTree::order to decide whether a name sees the declaration.
  uint32_t order = 0;
  Identifier *name = nullptr;
  Scope *scope = nullptr;
  // The previous declaration of the name in the same scope, or null.
  Symbol *prev = nullptr;
  DeclTree *tree = nullptr;
  // The entity, created on the first request. Null before that, and if is_templated.
  hir::Decl *entity = nullptr;

private:
  union {
    FunctionTree *function_tree = nullptr;
    Scope *namespace_scope;
    // Copies of the symbol share it.
    const Rare *rare;
  };

public:
  // The function that has a local symbol.
  FunctionTree *function() const {
    return holds == HasFunction ? function_tree : holds == HasRare ? rare->function : nullptr;
  }
  // The scope of a namespace, or null.
  Scope *members() const { return holds == HasMembers ? namespace_scope : nullptr; }
  ShortSpan<Symbol *const> set() const { return holds == HasRare ? rare->set : ShortSpan<Symbol *const>(); }
  Symbol *target() const { return holds == HasRare ? rare->target : nullptr; }
  ClassTree *through() const { return holds == HasRare ? rare->through : nullptr; }
  Class *target_class() const { return holds == HasRare ? rare->target_class : nullptr; }
  void setFunction(FunctionTree *f) {
    assert(holds == HasFunction);
    function_tree = f;
  }
  void setMembers(Scope *s) { namespace_scope = s, holds = HasMembers; }
  // Returns a copy of `rare` that only this symbol uses, to change it.
  Rare &ownRare(Arena &arena) {
    assert(holds != HasMembers);
    Rare *own = arena.create<Rare>(holds == HasRare ? *rare : Rare());
    if (holds != HasRare)
      own->function = function_tree;
    rare = own, holds = HasRare;
    return *own;
  }
};

// Follows using-declarations to the symbol that they name. A dependent using-declaration is returned itself.
inline Symbol *targetOf(Symbol *s) {
  while (s && s->kind == SymbolKind::Using && s->target())
    s = s->target();
  return s;
}

// The class that has targetOf(s), or null if that is no class member. `in`: the class that has `s`.
inline Class *classOfTarget(const Symbol *s, Class *in) {
  for (; s && s->kind == SymbolKind::Using && s->target(); s = s->target())
    in = s->target_class();
  return in;
}

// A growing array in an Arena, which runs no destructors.
template <class T> class ArenaList {
  T *data = nullptr;
  uint32_t count = 0, capacity = 0;

public:
  void push_back(const T &x, Arena &arena) {
    if (count == capacity) {
      capacity = capacity ? capacity * 2 : 4;
      T *larger = static_cast<T *>(arena.allocate(capacity * sizeof(T), alignof(T)));
      std::copy(data, data + count, larger);
      data = larger;
    }
    data[count++] = x;
  }
  T *begin() const { return data; }
  T *end() const { return data + count; }
  size_t size() const { return count; }
  bool empty() const { return !count; }
  T &operator[](size_t i) const { return data[i]; }
};

struct Nominated {
  Scope *scope;
  // Symbol::order at the using-directive, or 0 for an inline namespace.
  uint32_t order;
};

struct Waiting;

struct Scope {
  // Members that most scopes do not need.
  struct Rare {
    // Namespace.
    Symbol *symbol = nullptr;
    hir::NamespaceDecl *entity = nullptr;
    // For a scope that a qualified declarator enters again, e.g. "void A::f()": the scope whose names it shows.
    Scope *real = nullptr;
    // If `real` is set for an explicit specialization, e.g. "template <> void A<int>::f()": the instance A<int>, whose
    // bases are known.
    struct Class *instance = nullptr;
    ArenaList<Nominated> nominated = {};
  };
  static const Rare no_rare;

  enum Kind : uint8_t { Namespace, Class, Enum, TemplateParams, Params, Block } kind;
  // Namespace.
  bool is_inline = false;
  // Block: the body of a function or statement, whose parameters or condition are in the parent scope.
  bool is_body = false;
  // Params: some of waitingParams() have a name but no symbol.
  bool has_waiting_params = false;
  // A hash table from names to their newest declarations. Open addressing; the size is a power of two. In a namespace,
  // functions and templates that only friend declarations have declared are included as hidden symbols.
  uint32_t count = 0;
  ShortSpan<Symbol *> table = {};
  Scope *parent = nullptr;
  // Class, Enum.
  DeclTree *owner = nullptr;
  // Namespace: declarations that have not been parsed yet.
  Waiting *waiting = nullptr;
  const Rare *rare = &no_rare;

  Symbol *symbol() const { return rare->symbol; }
  hir::NamespaceDecl *entity() const { return rare->entity; }
  Scope *real() const { return rare->real; }
  struct Class *instance() const { return rare->instance; }
  const ArenaList<Nominated> &nominated() const { return rare->nominated; }
  Rare &ownRare(Arena &arena) {
    if (rare == &no_rare)
      rare = arena.create<Rare>();
    return const_cast<Rare &>(*rare);
  }

  Symbol *find(const Identifier *name) const {
    if (waiting && name->num_waiting)
      readWaiting(*name);
    return findKnown(name);
  }
  // Like find(), but does not parse waiting declarations.
  Symbol *findKnown(const Identifier *name) const {
    if (!count)
      return nullptr;
    for (uint32_t i = slotOf(name);; i = (i + 1) & (table.size() - 1))
      if (!table[i] || table[i]->name == name)
        return table[i];
  }
  void add(Symbol &s, Arena &arena);
  // Removes the newest declaration of a name. An older one must exist.
  void remove(const Symbol &s);

private:
  void readWaiting(const Identifier &name) const;
  uint32_t slotOf(const Identifier *name) const {
    return uint32_t((reinterpret_cast<uintptr_t>(name) >> 3) * 0x9e3779b97f4a7c15 >> 32) & (table.size() - 1);
  }
};
inline constexpr Scope::Rare Scope::no_rare;

// An argument of a template.
struct ArgTree {
  // Exactly one of `type`, `value` and `tmpl` is set. `tmpl` is the name of a template, or possibly of a type
  // parameter.
  TypeTree *type = nullptr;
  ExprTree *value = nullptr;
  NameTree *tmpl = nullptr;
  bool is_expansion = false;
  // The first token of the argument.
  uint32_t first = 0;
};

// A name with its nested-name-specifier and template arguments, e.g. A<int>::template b<T>.
struct NameTree {
  // Members that most names do not need.
  struct Rare {
    ShortSpan<const ArgTree> args = {};
    // What is before the last "::": the name `scope`, the type `scope_type` if it is no name, e.g. decltype(x)::, or
    // null.
    NameTree *scope = nullptr;
    TypeTree *scope_type = nullptr;
    // The type that a conversion function converts to or that a destructor destroys.
    TypeTree *type = nullptr;
    // The class that has `symbol`, or null if it is a class around the name.
    Class *in = nullptr;
    // A class around the name with a base that the parser does not know, e.g. a dependent one. The base may have a
    // member with the name, too.
    ClassTree *local_class = nullptr;
  };
  static const Rare no_rare;

  Extent extent;
  DepthMask mask = 0;
  // Declarations with a larger Symbol::order are not visible.
  uint32_t order = 0;
  bool is_global : 1 = false;
  bool has_args : 1 = false;
  // After "typename".
  bool is_typename : 1 = false;
  // "template" is in front of it.
  bool has_template_keyword : 1 = false;
  // The callee of a call without dependent operands: argument-dependent lookup in an instance ignores functions that
  // are declared later.
  bool has_known_operands : 1 = false;
  // The scope is dependent, so `symbol` is null, but the class template that it names has a type with this name.
  bool is_type_of_pattern : 1 = false;
  bool is_array_operator : 1 = false;
  // Lookup found nothing and no call follows, so only a base of `local_class` can have the name.
  bool is_member_or_missing : 1 = false;
  FunctionKind function_kind = FunctionKind::Plain;
  Tok op = Tok::Eof;
  // Null for the scope of "::x", see is_global. Constructors, conversions and operators have names as "{ctor}",
  // "operator type" and "operator+".
  Identifier *id = nullptr;
  // The newest declaration that lookup finds where the name is written. Null if the scope is dependent, or if nothing
  // has the name yet and only argument-dependent lookup can find it.
  Symbol *symbol = nullptr;
  // The scope in which the name is written, for argument-dependent lookup in instances and for diagnostics.
  Scope *from = nullptr;
  // Copies of the name share it.
  const Rare *rare = &no_rare;

  ShortSpan<const ArgTree> args() const { return rare->args; }
  NameTree *scope() const { return rare->scope; }
  TypeTree *scope_type() const { return rare->scope_type; }
  TypeTree *type() const { return rare->type; }
  Class *in() const { return rare->in; }
  ClassTree *local_class() const { return rare->local_class; }
  bool isQualified() const { return scope() || scope_type() || is_global; }
  // Returns a copy of `rare` that only this name uses, to change it.
  Rare &ownRare(Arena &arena) {
    Rare *own = arena.create<Rare>(*rare);
    rare = own;
    return *own;
  }
  void setIn(Class *c, Arena &arena) {
    if (c != in())
      ownRare(arena).in = c;
  }
};
inline constexpr NameTree::Rare NameTree::no_rare;

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

enum class TypeTreeKind : uint8_t {
  // builtin
  Builtin,
  // name; its declaration has to be a type.
  Name,
  // decl: a ClassTree or EnumTree that is declared or defined here.
  Tag,
  // element, also for the kinds up to Complex.
  Pointer,
  LValueReference,
  RValueReference,
  // name: the class.
  MemberPointer,
  // value: the bound, or null.
  Array,
  // params
  Function,
  // The element with more qualifiers or attributes.
  Qualified,
  Atomic,
  Complex,
  // value; Decltype: builtin is DecltypeAuto for decltype(auto).
  Decltype,
  Typeof,
  // element: typeof with a type, and __typeof_unqual.
  TypeofType,
  // builtin: Auto or DecltypeAuto, name: the concept in front of it or null, slot: of the invented parameter + 1.
  Auto,
  // __underlying_type(T) and its like: transform, element.
  Transform,
  // A placeholder for a deduced class type. name: the class template.
  Deduced,
  // T...[value]; element: T.
  PackElement,
  // value: the width.
  BitInt,
};

// What an attribute says. The arguments are read as the attribute needs them.
struct AttributeTree {
  Extent extent;
  // The attribute namespace, e.g. gnu in [[gnu::used]], or null.
  const Identifier *scope = nullptr;
  Identifier *name = nullptr;
  // Null if the attribute is unknown.
  const hir::AttributeRule *rule = nullptr;
  // A type as the only argument.
  TypeTree *type = nullptr;
  // The first argument if it is an identifier.
  const Identifier *word = nullptr;
  ShortSpan<ExprTree *const> args = {};
  DepthMask mask = 0;
  bool in_brackets = false, is_alignas = false;
  // "..." is behind the type.
  bool is_expansion = false;
  // For an attribute from #pragma clang attribute: the token that extents are relative to. Otherwise null: they are
  // relative to DeclTree::base.
  const Token *base = nullptr;
  // Whether the attribute can appear here has been checked.
  bool is_placed = false;
  hir::WrittenAttribute written() const { return {scope ? scope->name : "", name->name, in_brackets}; }
};
using AttributeTrees = ShortSpan<const AttributeTree>;

struct FunctionTypeTree {
  ShortSpan<ParamTree *const> params = {};
  bool is_variadic = false;
  // The number of parameters at the end of `params` that have ParamTree::sized.
  uint8_t num_sizes = 0;
  // C: false for f(), and for the definition f(a, b) int a, b; {}.
  bool has_prototype = true;
  uint8_t quals = 0, ref_qualifier = 0;
  // has_noexcept: noexcept, throw() or noexcept(value). may_throw: throw(X). is_noexcept_waiting: the operand of a
  // member of a class is parsed after the class.
  bool has_noexcept : 1 = false, is_empty_throw : 1 = false, may_throw : 1 = false, is_noexcept_waiting : 1 = false;
  // The function has a trailing return type.
  bool has_trailing_result = false;
  // C: __attribute__((noreturn)) behind the parameters.
  bool is_noreturn = false;
  // The types of throw(X), empty for throw(...).
  ShortSpan<const ArgTree> thrown = {};
  ExprTree *noexcept_value = nullptr;
  bool isNoexcept() const { return has_noexcept && !noexcept_value && !is_noexcept_waiting; }
  // Whether both have the same exception specification. Also false if the parser cannot tell.
  bool saysSame(const FunctionTypeTree &t) const {
    return has_noexcept == t.has_noexcept && !noexcept_value && !t.noexcept_value && thrown.empty() && t.thrown.empty();
  }
  ExprTree *requires_clause = nullptr;
  // For "F f;" where F is a typedef of a function type: the type F. The parser does not know its parameters.
  const TypeTree *named = nullptr;
  // A FunctionTree with the slots of the parameters. Also exists for a type without a function, e.g. void (*)(int x).
  FunctionTree *tree = nullptr;
};

struct TypeTree {
  TypeTreeKind kind;
  TypeKind builtin = TypeKind::Void;
  uint8_t quals = 0;
  // Typeof and TypeofType: typeof_unqual, which removes the qualifiers.
  bool is_unqualified : 1 = false;
  // Atomic: _Atomic(T) type specifier, not the _Atomic qualifier.
  bool is_atomic_specifier : 1 = false;
  // Array: [*], and the qualifiers in [const n], which are those of the pointer.
  bool is_star : 1 = false;
  // Array: [static n].
  bool is_static : 1 = false;
  bool is_unsigned_bit_int : 1 = false;
  uint8_t bracket_quals : 3 = 0;
  union {
    // Array: 1 + the token of the name that has the type, or 0.
    uint32_t slot = 0;
    uint32_t transform;
    // Qualified.
    uint32_t num_attributes;
  };
  DepthMask mask = 0;
  Extent extent;
  TypeTree *element = nullptr;
  union {
    NameTree *name = nullptr;
    ExprTree *value;
    DeclTree *decl;
    const FunctionTypeTree *function;
    // Qualified.
    const AttributeTree *first_attribute;
  };
  // The type if it is not dependent, cached by Types::of(). Null before the first request.
  mutable QualType known;
  AttributeTrees attributes() const {
    return kind == TypeTreeKind::Qualified ? AttributeTrees(first_attribute, num_attributes) : AttributeTrees();
  }
};

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

enum class ExprKind : uint8_t {
  // An expression with an error that was reported.
  Invalid,
  // token: extent.at.
  Number,
  Character,
  // From extent.first to extent.last.
  String,
  // is_true
  Bool,
  Nullptr,
  This,
  // __func__ and its like: op.
  FunctionName,
  // name
  Name,
  // a
  Paren,
  // op, a. The operand of & can be the name of a member.
  Unary,
  Postfix,
  // op, a, b: also assignments, comma, .* and ->*.
  Binary,
  // a ? b : c; b is null for a ?: c.
  Conditional,
  // a, list
  Call,
  Subscript,
  // a, name; op: Dot or Arrow.
  Member,
  // type, a: (T)a.
  Cast,
  // op: StaticCast or the like; type, a.
  NamedCast,
  // type, list; is_list: with braces.
  Construct,
  // (T){...}: type, a.
  CompoundLiteral,
  // { list }
  BracedList,
  // In a BracedList: .word = a, or [b] = a, [b ... c] = a.
  Designated,
  // op: Sizeof, Alignof, Typeid or Noexcept; type or a.
  // is_list: an operand of typeid with braces, which can be those of a lambda.
  Query,
  // sizeof...(name)
  PackSize,
  // a...[b]; a: a Name.
  PackElement,
  // allocation
  New,
  // a; is_array, is_global
  Delete,
  // a or null
  Throw,
  // op: CoAwait or CoYield; a, which can be a BracedList.
  Await,
  // lambda
  Lambda,
  // op; a: the operand with packs, b: the other one or null; is_left: (... op a).
  Fold,
  // a...
  Expansion,
  // requirements
  Requires,
  // block
  Statement,
  // trait, types
  Trait,
  // __builtin_offsetof(type, a): a uses Object for the object.
  Offsetof,
  Object,
  // a, type
  VAArg,
  // types
  TypesCompatible,
  // a, type; op: BuiltinBitCast or BuiltinConvertVector.
  BuiltinCast,
  // _Generic
  Generic,
  // __builtin_choose_expr(a, b, c)
  Choose,
  // word
  LabelAddress,
  // __builtin_available: version
  Available,
  // A concept-id, e.g. C<int>, is a Name.
};

struct Allocation {
  bool is_global = false;
  ShortSpan<ExprTree *const> placement = {};
  TypeTree *type = nullptr;
  // The first bound of an array, which is not in the type; null for [] with an initializer.
  bool is_array = false;
  ExprTree *count = nullptr;
  // A list in parentheses or a BracedList, see is_list.
  bool has_init = false, is_list = false;
  ShortSpan<ExprTree *const> init = {};
};

struct Requirement {
  enum Kind : uint8_t { Simple, Type, Compound, Nested } kind = Simple;
  ExprTree *value = nullptr;
  TypeTree *type = nullptr;
  bool is_noexcept = false;
  // -> C<args>
  NameTree *constraint = nullptr;
};
struct RequiresTree {
  bool has_params = false;
  // A FunctionTree with the slots of the parameters, which have a Frame of their own.
  FunctionTree *tree = nullptr;
  std::span<ParamTree *const> params = {};
  std::span<const Requirement> requirements = {};
};

struct GenericChoice {
  // Null: default.
  TypeTree *type;
  ExprTree *value;
};

// Whether the kind has operands or a list, so that the tree is an OperationTree.
constexpr bool hasOperands(ExprKind k) {
  switch (k) {
  case ExprKind::Invalid:
  case ExprKind::Number:
  case ExprKind::Character:
  case ExprKind::String:
  case ExprKind::Bool:
  case ExprKind::Nullptr:
  case ExprKind::This:
  case ExprKind::FunctionName:
  case ExprKind::Name:
  case ExprKind::PackSize:
  case ExprKind::New:
  case ExprKind::Lambda:
  case ExprKind::Requires:
  case ExprKind::Statement:
  case ExprKind::Object:
  case ExprKind::LabelAddress:
  case ExprKind::Available:
    return false;
  default:
    return true;
  }
}
constexpr bool hasList(ExprKind k) {
  return k == ExprKind::Call || k == ExprKind::Subscript || k == ExprKind::Construct || k == ExprKind::BracedList ||
         k == ExprKind::Trait || k == ExprKind::TypesCompatible || k == ExprKind::Generic;
}

struct OperationTree;

// An OperationTree if hasOperands(kind): most trees are names and numbers.
struct ExprTree {
  ExprKind kind = ExprKind::Invalid;
  Tok op = Tok::Eof;
  bool is_true : 1 = false, is_list : 1 = false, is_array : 1 = false, is_global : 1 = false, is_left : 1 = false;
  uint16_t trait : 11 = 0;
  DepthMask mask = 0;
  Extent extent;
  // The length of the list.
  uint32_t count = 0;
  union {
    NameTree *name = nullptr;
    TypeTree *type;
    Allocation *allocation;
    LambdaTree *lambda;
    RequiresTree *requirements;
    StmtTree *block;
    Identifier *word;
    // Designated: `c` if there is a b ([b ... c] = a), otherwise `word` (.word = a).
    ExprTree *c;
    // FunctionName: the function whose body has the __func__, or null.
    const FunctionTree *function;
    // Available: the version of macOS, see parseMacOSVersion(), or 0 for any.
    uint32_t version;
  };

  ExprTree() = default;
  ExprTree(const ExprTree &) = delete;
  inline ExprTree *&a();
  inline ExprTree *&b();
  ExprTree *a() const { return const_cast<ExprTree *>(this)->a(); }
  ExprTree *b() const { return const_cast<ExprTree *>(this)->b(); }
  inline ShortSpan<ExprTree *const> list() const;
  inline ShortSpan<const ArgTree> types() const;
  inline ShortSpan<const GenericChoice> choices() const;
  inline void setList(ShortSpan<ExprTree *const> list);
  inline void setTypes(ShortSpan<const ArgTree> types);
  inline void setChoices(ShortSpan<const GenericChoice> choices);
};

struct OperationTree : ExprTree {
  ExprTree *first = nullptr;
  union {
    ExprTree *second = nullptr;
    ExprTree *const *items;
    const ArgTree *types;
    const GenericChoice *choices;
  };
  static OperationTree &of(ExprTree &e) {
    assert(hasOperands(e.kind));
    return static_cast<OperationTree &>(e);
  }
  static const OperationTree &of(const ExprTree &e) { return of(const_cast<ExprTree &>(e)); }
};
static_assert(sizeof(ExprTree) == 32 && sizeof(OperationTree) == 48);

inline ExprTree *&ExprTree::a() { return OperationTree::of(*this).first; }
inline ExprTree *&ExprTree::b() {
  assert(!hasList(kind));
  return OperationTree::of(*this).second;
}
inline ShortSpan<ExprTree *const> ExprTree::list() const {
  assert(hasList(kind));
  return {OperationTree::of(*this).items, count};
}
inline ShortSpan<const ArgTree> ExprTree::types() const {
  assert(kind == ExprKind::Trait || kind == ExprKind::TypesCompatible);
  return {OperationTree::of(*this).types, count};
}
inline ShortSpan<const GenericChoice> ExprTree::choices() const {
  assert(kind == ExprKind::Generic);
  return {OperationTree::of(*this).choices, count};
}
inline void ExprTree::setList(ShortSpan<ExprTree *const> list) {
  assert(hasList(kind));
  OperationTree::of(*this).items = list.data(), count = uint32_t(list.size());
}
inline void ExprTree::setTypes(ShortSpan<const ArgTree> types) {
  assert(kind == ExprKind::Trait || kind == ExprKind::TypesCompatible);
  OperationTree::of(*this).types = types.data(), count = uint32_t(types.size());
}
inline void ExprTree::setChoices(ShortSpan<const GenericChoice> choices) {
  assert(kind == ExprKind::Generic);
  OperationTree::of(*this).choices = choices.data(), count = uint32_t(choices.size());
}
inline bool hasError(ShortSpan<ExprTree *const> list) {
  return std::ranges::any_of(list, [](const ExprTree *e) { return e->mask & HasError; });
}

//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

enum class DeclTreeKind : uint8_t {
  Variable,
  Param,
  Field,
  // Structured bindings.
  Binding,
  Function,
  Class,
  Enum,
  Enumerator,
  Typedef,
  Template,
  TemplateParam,
  Using,
  StaticAssert,
  Friend,
  Instantiation,
  Asm,
};

struct DeclTree {
  // Members that most declarations do not need.
  struct Rare {
    AttributeTrees attributes = {};
    // Function: the index in Unit::pushed_attributes of the attributes from #pragma clang attribute.
    uint32_t pushed_attributes = 0;
    // The value of the #pragma pack in effect, or 0.
    uint32_t pack = 0;
    // Function, variable, class, enumeration: the declared name if it is qualified or has template arguments.
    NameTree *qualified = nullptr;
    // Function, variable: the operand of asm("name").
    std::string_view asm_name;
    DeclTree *next_declaration = nullptr;
    // Conversion function: the type that it converts to.
    TypeTree *converted = nullptr;
  };
  static const Rare no_rare;

  const DeclTreeKind kind;
  bool is_templated = false;
  Access access = Access::Public;
  // The visibility that the enclosing #pragma GCC visibility or namespace gives.
  hir::Visibilities visibility;
  // The number of enclosing template parameter lists.
  uint32_t depth = 0;
  Extent extent;
  // The first token of the enclosing declaration at namespace scope.
  uint32_t base = 0;
  // Null for a declaration without a name.
  Symbol *symbol = nullptr;
  Identifier *name = nullptr;
  // The scope in which names in the declaration are looked up.
  Scope *scope = nullptr;
  // Copies of the tree share it.
  const Rare *rare = &no_rare;

  AttributeTrees attributes() const { return rare->attributes; }
  uint32_t pushed_attributes() const { return rare->pushed_attributes; }
  uint32_t pack() const { return rare->pack; }
  NameTree *qualified() const { return rare->qualified; }
  std::string_view asm_name() const { return rare->asm_name; }
  // Returns a copy of `rare` that only this tree uses, to change it.
  Rare &ownRare(Arena &arena) {
    Rare *own = arena.create<Rare>(*rare);
    rare = own;
    return *own;
  }
  void setAttributes(AttributeTrees a, Arena &arena) {
    if (!a.empty() || !attributes().empty())
      ownRare(arena).attributes = a;
  }
  void setPack(uint32_t p, Arena &arena) {
    if (p)
      ownRare(arena).pack = p;
  }
  explicit DeclTree(DeclTreeKind kind) : kind(kind) {}
};
inline constexpr DeclTree::Rare DeclTree::no_rare;

// The decl-specifier-seq of a declaration.
struct Specifiers {
  Extent extent;
  Storage storage = Storage::None;
  // is_thread: thread_local or __thread.
  bool is_thread = false, may_run_code = false;
  bool is_inline = false, is_noreturn = false, is_constexpr = false, is_consteval = false, is_constinit = false;
  bool is_virtual = false, is_explicit = false, is_friend = false, is_mutable = false, is_extern_c = false;
  AttributeTrees attributes = {};
  TypeTree *type = nullptr;
  ExprTree *explicit_value = nullptr;
  // Returns the token of constexpr, consteval or constinit, or Eof if there is none.
  Tok constantWord() const {
    return is_constexpr ? Tok::Constexpr : is_consteval ? Tok::Consteval : is_constinit ? Tok::Constinit : Tok::Eof;
  }
  // Whether there are only specifiers that a type-id can have, e.g. no storage class.
  bool isPlain() const {
    return storage == Storage::None && !(is_thread | is_inline | is_noreturn | is_constexpr | is_consteval |
                                         is_constinit | is_virtual | is_explicit | is_friend | is_mutable);
  }
};

enum class InitStyle : uint8_t { None, Copy, Direct, List, CopyList };

// A variable, a parameter, a field or a static member.
struct ValueTree : DeclTree {
  static bool isKind(DeclTreeKind k) {
    return k == DeclTreeKind::Variable || k == DeclTreeKind::Param || k == DeclTreeKind::Field;
  }
  Specifiers *specifiers = nullptr;
  TypeTree *type = nullptr;
  // The initializer, or the expressions of a list in parentheses. A list in braces is one BracedList.
  ShortSpan<ExprTree *const> init = {};
  InitStyle style = InitStyle::None;
  // Caches the result of Parser::hasKnownType() for a placeholder type.
  mutable bool is_type_examined : 1 = false, has_known_type : 1 = false;
  // The variable of a range-based for statement whose type, written or deduced from the range, is not dependent.
  bool is_known_element : 1 = false;
  explicit ValueTree(DeclTreeKind kind) : DeclTree(kind) {}
};

// A ValueTree that is not a parameter.
struct VariableTree : ValueTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Variable || k == DeclTreeKind::Field; }
  // The definition, which can be this declaration.
  VariableTree *definition = nullptr;
  // Field: the width of a bit-field, or null.
  ExprTree *bit_width = nullptr;
  // For an anonymous union outside of classes: a variable for each member, whose Symbol::target() is the member.
  ShortSpan<Symbol *const> anonymous_members = {};
  VariableTree *next_declaration() const { return static_cast<VariableTree *>(rare->next_declaration); }
  explicit VariableTree(DeclTreeKind kind = DeclTreeKind::Variable) : ValueTree(kind) {}
};

struct ParamTree : ValueTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Param; }
  bool is_pack = false;
  // An explicit object parameter: "this X x".
  bool is_object = false;
  uint32_t list_depth = 0;
  // Symbol::order for the symbol, which is created only if something names the parameter.
  uint32_t order = 0;
  // For an implicit parameter that has the size of an object: the parameter with pass_object_size that points to the
  // object. Otherwise null.
  const ParamTree *sized = nullptr;
  ParamTree() : ValueTree(DeclTreeKind::Param) {}
};
// Returns the attribute pass_object_size or pass_dynamic_object_size of a parameter, or null.
const AttributeTree *sizeAttribute(const ParamTree &p);
// Returns the qualifiers of a parameter as written. The qualifiers of an array belong to the elements, so the result is
// 0.
inline unsigned qualsOf(const ParamTree &p) { return p.type->kind == TypeTreeKind::Array ? 0 : p.type->quals; }

struct BindingTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Binding; }
  Specifiers *specifiers = nullptr;
  TypeTree *type = nullptr;
  std::span<Symbol *const> names = {};
  // The tokens of the names.
  std::span<const uint32_t> places = {};
  InitStyle style = InitStyle::None;
  ShortSpan<ExprTree *const> init = {};
  bool has_known_range = false;
  BindingTree() : DeclTree(DeclTreeKind::Binding) {}
};

struct MemberInitTree {
  Extent extent;
  // A member of the class by its name only, or a base.
  NameTree *name = nullptr;
  bool is_list = false, is_expansion = false;
  ShortSpan<ExprTree *const> args = {};
};

struct FunctionTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Function; }
  Specifiers *specifiers = nullptr;
  // A type of kind Function, possibly inside other types. Null for the declarator of a typedef of a function type, and
  // while the parameters are parsed.
  TypeTree *type = nullptr;
  ShortSpan<ParamTree *const> params = {};
  // The size of the Frame, which has the parameters and all declarations in blocks.
  uint32_t num_slots = 0;
  ShortSpan<const MemberInitTree> inits = {};
  // Names in the body see the declarations before this number.
  uint32_t order = 0;
  // The first token of a body that has not been parsed yet.
  uint32_t body_token = 0;
  // The first co_await, co_yield or co_return in the body, which make it that of a coroutine, or 0.
  uint32_t coroutine_token = 0;
  // The body is parsed only when Unit::readBody() or Unit::BodyReader asks for it.
  bool is_body_waiting = false;
  // An instance was checked without an error and without a discarded statement, so checkPattern() need not check the
  // template.
  bool is_checked = false;
  // The body names a consteval function, or one whose body does.
  bool names_consteval = false;
  FunctionKind function_kind = FunctionKind::Plain;
  Tok op = Tok::Eof;
  bool is_array_operator = false;
  bool is_static = false, is_override = false, is_final = false, is_pure = false;
  // Has the attribute overloadable, so its name is mangled in C, too.
  bool is_overloadable = false;
  bool is_deleted = false, is_defaulted = false;
  bool is_definition = false, has_function_try = false;
  // #pragma STDC FENV_ACCESS ON applies to a part of the body.
  bool is_strict_fp = false;
  // The declaration or the body has an error that was reported.
  bool has_error = false;
  // A deduction guide.
  bool is_guide = false;
  StmtTree *body = nullptr;
  Scope *body_scope = nullptr;
  // The innermost class around the function, or null. For the operator() of a lambda, the closure type.
  ClassTree *owner = nullptr;
  // The declaration with the body, which can be this one.
  FunctionTree *definition = nullptr;
  Scope *params_scope = nullptr;
  TypeTree *converted() const { return rare->converted; }
  FunctionTree *next_declaration() const { return static_cast<FunctionTree *>(rare->next_declaration); }
  FunctionTree() : DeclTree(DeclTreeKind::Function) {}
  // Whether a member function has no implicit object parameter: it is static, or has an explicit object parameter.
  bool isStaticMember() const {
    return is_static || (!params.empty() && params[0]->is_object) ||
           (function_kind == FunctionKind::Operator && (op == Tok::New || op == Tok::Delete));
  }
};
// Only the first `max_waiting_params` parameters get their symbols on the first use. Later ones get them at once, so
// that a lookup compares few names.
constexpr size_t max_waiting_params = 8;
inline std::span<ParamTree *const> waitingParams(const FunctionTree &f) {
  const std::span<ParamTree *const> params = f.params;
  return params.first(std::min(params.size(), max_waiting_params));
}

struct BaseTree {
  Extent extent;
  TypeTree *type = nullptr;
  bool is_virtual = false, is_expansion = false;
  Access access = Access::Public;
};

struct ClassTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Class; }
  // Struct, Class or Union.
  Tok key = Tok::Struct;
  bool is_definition = false, is_final = false, is_lambda = false;
  // The closing brace was read.
  bool is_read = false;
  // A lookup in the bases is in progress. Stops the recursion for struct A : B {}; struct B : A {};
  bool is_searched = false;
  // First declared by an elaborated-type-specifier, e.g. "struct S *p;".
  bool is_elaborated = false;
  // There are definitions of friend functions in it.
  bool defines_friends = false;
  // A using-declaration in it is not public.
  bool has_hidden_using = false;
  // Such a using-declaration in another class names a member of this one.
  bool has_hidden_member = false;
  // A member with an error was reported: it can lack members and friends.
  bool has_broken_member = false;
  std::span<const BaseTree> bases = {};
  std::span<DeclTree *const> members = {};
  Scope *inner = nullptr;
  uint32_t num_slots = 0;
  // Unit::num_orders at the braces.
  uint32_t begin_order = 0, end_order = 0;
  // The definition, which can be this one.
  ClassTree *definition = nullptr;
  // The template whose pattern this class is, or null.
  TemplateTree *tmpl = nullptr;
  // The function that has a local class, or null.
  FunctionTree *function = nullptr;
  LambdaTree *lambda = nullptr;
  // For an explicit specialization outside of templates: the Class.
  Class *specialized = nullptr;
  // Explicit specializations of member templates that are declared in the class.
  ArenaList<TemplateTree *> specializations = {};
  // C23: the symbol of the first definition of the tag, which provides the type. This definition only has to match it.
  Symbol *repeated = nullptr;
  ClassTree() : DeclTree(DeclTreeKind::Class) {}
};

struct EnumeratorTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Enumerator; }
  ExprTree *value = nullptr;
  uint32_t index = 0;
  EnumTree *of = nullptr;
  EnumeratorTree() : DeclTree(DeclTreeKind::Enumerator) {}
};

struct EnumTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Enum; }
  bool is_scoped = false, is_definition = false, is_elaborated = false;
  TypeTree *underlying = nullptr;
  std::span<EnumeratorTree *const> enumerators = {};
  Scope *inner = nullptr;
  EnumTree *definition = nullptr;
  FunctionTree *function = nullptr;
  // C23: the symbol of the first definition of the tag, which provides the type. This definition only has to match it.
  Symbol *repeated = nullptr;
  EnumTree() : DeclTree(DeclTreeKind::Enum) {}
};

struct TypedefTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Typedef; }
  TypeTree *type = nullptr;
  // The class or enumeration without a name that gets the name of the typedef, or null.
  DeclTree *unnamed = nullptr;
  TypedefTree() : DeclTree(DeclTreeKind::Typedef) {}
};

struct TemplateParamTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::TemplateParam; }
  SymbolKind param_kind = SymbolKind::TypeParam;
  bool is_pack = false;
  // Invented for "auto" as the type of a function parameter.
  bool is_invented = false;
  // Type: the type-constraint, e.g. C in "template <C T>", or null.
  NameTree *constraint = nullptr;
  // Value: the type.
  TypeTree *type = nullptr;
  // Template: the parameters of the template template parameter.
  std::span<TemplateParamTree *const> params = {};
  // Template: its own. Type, with a cursor: that of the template which has the parameter.
  ExprTree *requires_clause = nullptr;
  bool has_default = false;
  uint32_t default_at = 0;
  ArgTree default_arg = {};
  TemplateParamTree() : DeclTree(DeclTreeKind::TemplateParam) {}
};
using TemplateParamTrees = std::span<TemplateParamTree *const>;

struct TemplateTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Template; }
  TemplateParamTrees params = {};
  Scope *params_scope = nullptr;
  ExprTree *requires_clause = nullptr;
  // The class, function, variable or typedef that this is a template of. A concept has `value` instead.
  DeclTree *pattern = nullptr;
  ExprTree *value = nullptr;
  // A partial specialization, or an explicit one if `params` is empty. `args` has the template arguments.
  bool is_specialization = false;
  // The "template <>" is for the enclosing class: template <> void A<int>::f() {}
  bool is_member = false;
  // A member template, or a partial specialization of one, that replaces the one of an instance: template <> template
  // <class T> void A<int>::f(T);
  bool is_member_specialization = false;
  // The type of a parameter needs a check: it can be a class, which may not be structural, or a member of a class,
  // which may be private.
  bool has_class_param = false;
  // The list of parameters has an error, so the number of parameters can be wrong.
  bool has_param_error = false;
  std::span<const ArgTree> args = {};
  Symbol *primary = nullptr;
  // previous: the declaration before this one, or null. Only the first declaration has `last` and `partials`.
  TemplateTree *previous = nullptr, *last = nullptr, *definition = nullptr;
  ArenaList<TemplateTree *> partials = {};
  // Class: the deduction guides.
  ArenaList<TemplateTree *> guides = {};
  TemplateTree() : DeclTree(DeclTreeKind::Template) {}
};

// Returns the tree that declares the symbol, for a template its pattern. Null for a concept.
inline DeclTree *patternOf(const Symbol &s) {
  return s.tree && s.tree->kind == DeclTreeKind::Template ? static_cast<TemplateTree *>(s.tree)->pattern : s.tree;
}
inline bool declaresFunction(const Symbol &s) {
  const DeclTree *of = patternOf(s);
  return s.kind == SymbolKind::Function || s.kind == SymbolKind::Set || (of && of->kind == DeclTreeKind::Function);
}
inline bool declaresVariable(const Symbol &s) {
  const DeclTree *of = patternOf(s);
  return s.kind == SymbolKind::Variable || (of && of->kind == DeclTreeKind::Variable);
}
// Whether the numbers of parameters allow the same type. They differ for f() and f(void), a declaration by a typedef
// ("F f;") has no parameters, and a pack can become any number of them.
inline bool mayHaveSameParams(const FunctionTree &a, const FunctionTree &b) {
  const auto is_open = [](const FunctionTree &t) {
    return t.type->function->named || std::ranges::any_of(t.params, [](const ParamTree *p) { return p->is_pack; });
  };
  return a.params.size() == b.params.size() || a.params.size() + b.params.size() == 1 || is_open(a) || is_open(b);
}

struct UsingTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Using; }
  NameTree *target = nullptr;
  // may_be_missing: [[clang::using_if_exists]].
  bool is_typename = false, is_expansion = false, may_be_missing = false;
  UsingTree(DeclTreeKind kind = DeclTreeKind::Using) : DeclTree(kind) {}
};

struct StaticAssertTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::StaticAssert; }
  ExprTree *condition = nullptr, *message = nullptr;
  StaticAssertTree() : DeclTree(DeclTreeKind::StaticAssert) {}
};

struct FriendTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Friend; }
  // Exactly one of `type` and `decl` is set. A function or class template is a TemplateTree.
  TypeTree *type = nullptr;
  DeclTree *decl = nullptr;
  // friend T...;
  bool is_expansion = false;
  FriendTree() : DeclTree(DeclTreeKind::Friend) {}
};

// template struct A<int>; and extern template.
struct InstantiationTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Instantiation; }
  bool is_extern = false;
  // `class_name` for a class, `decl` for a function or variable.
  NameTree *class_name = nullptr;
  DeclTree *decl = nullptr;
  InstantiationTree() : DeclTree(DeclTreeKind::Instantiation) {}
};

struct AsmTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Asm; }
  std::string_view text;
  AsmTree() : DeclTree(DeclTreeKind::Asm) {}
};

template <class T> T *as(DeclTree *d) {
  assert(!d || T::isKind(d->kind));
  return static_cast<T *>(d);
}
template <class T> const T *as(const DeclTree *d) { return as<T>(const_cast<DeclTree *>(d)); }

//===----------------------------------------------------------------------===//
// Lambdas
//===----------------------------------------------------------------------===//

struct CaptureTree {
  Extent extent;
  bool is_this = false, is_star_this = false, by_reference = false, is_expansion = false;
  // The captured name, or null for a capture with an initializer.
  NameTree *name = nullptr;
  // [x = value]: a variable of LambdaTree::own.
  VariableTree *variable = nullptr;
  const Identifier *id() const { return name ? name->id : variable ? variable->name : nullptr; }
};

struct LambdaTree {
  // The class, whose only member is the operator (a FunctionTree or a TemplateTree of one).
  ClassTree *record = nullptr;
  FunctionTree *call = nullptr;
  TemplateTree *call_template = nullptr;
  bool captures_by_copy = false, captures_by_reference = false, is_mutable = false;
  std::span<const CaptureTree> captures = {};
  // A FunctionTree with the slots of the variables that captures with an initializer declare. They have a Frame of
  // their own, between the one around the lambda and the class. Null if there are none.
  FunctionTree *own = nullptr;
};

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

enum class StmtKind : uint8_t {
  Null,
  // value
  Expression,
  // decls
  Declaration,
  // list
  Block,
  // init, condition, body, other; is_constexpr, is_consteval, is_negated
  If,
  // init, condition, body
  Switch,
  While,
  // body, value
  Do,
  // init, condition, step, body
  For,
  // init, decls: one VariableTree or BindingTree without an initializer; value: the range; body
  RangeFor,
  // The same, of "template for"; expansion
  Expansion,
  // value, value_end or null, body
  Case,
  Default,
  // word, body
  Label,
  Goto,
  // value
  IndirectGoto,
  Break,
  Continue,
  Return,
  CoReturn,
  // body, handlers
  Try,
  // assembly
  Asm,
  LoopHint,
};
struct LoopHintRule {
  enum Flag : uint8_t { Enable = 1, Disable = 2, Full = 4, Safety = 8, Number = 16, Width = 32, Bare = 64, No = 128 };
  std::string_view name;
  uint8_t category, flags;
};
struct LoopHintTree {
  SourceLoc loc;
  const LoopHintRule *rule;
  std::string_view text;
  ExprTree *value = nullptr;
};

struct HandlerTree {
  Extent extent;
  // Null: "...".
  VariableTree *variable = nullptr;
  StmtTree *body = nullptr;
};

struct AsmOperandTree {
  std::string_view constraint, name;
  ExprTree *value;
};
struct AsmStmtTree {
  std::string_view text;
  std::span<const AsmOperandTree> outputs = {}, inputs = {};
  std::span<const std::string_view> clobbers = {};
  std::span<Identifier *const> labels = {};
  bool is_basic = false, is_volatile = false;
};

// An expansion statement, "template for". The loop variable and the body are in an implicit template, whose only
// parameter is the index of the element.
struct ExpansionTree {
  const FunctionTree *function;
  // The depth of the implicit template parameter list.
  uint32_t depth;
  // The slots of the declarations in the statement.
  uint32_t first_slot, num_slots;
};

// An expression, or a declaration of one variable.
struct ConditionTree {
  ExprTree *value = nullptr;
  DeclTree *variable = nullptr;
};

struct StmtTree {
  StmtKind kind;
  bool is_constexpr = false, is_consteval = false, is_negated = false;
  // is_must_tail: a return statement with the attribute musttail.
  bool is_fallthrough = false, is_must_tail = false;
  hir::Likelihood likelihood = hir::Likelihood::Unknown;
  Extent extent;
  union {
    // Block.
    ShortSpan<StmtTree *const> list = {};
    // Declaration, RangeFor, Expansion.
    ShortSpan<DeclTree *const> decls;
    // Try.
    ShortSpan<const HandlerTree> handlers;
    // LoopHint.
    ShortSpan<const LoopHintTree> hints;
  };
  // __label__ names of a block.
  ShortSpan<Identifier *const> labels = {};
  StmtTree *init = nullptr;
  ConditionTree condition = {};
  // Null: the operand of [[assume(x)]], or null. `body` is then the statement for the previous assumption, or null.
  ExprTree *value = nullptr;
  union {
    // Case.
    ExprTree *value_end = nullptr;
    // Label, Goto.
    Identifier *word;
    // Asm.
    AsmStmtTree *assembly;
    const ExpansionTree *expansion;
  };
  StmtTree *body = nullptr, *other = nullptr;
};
} // namespace lamvil::front
