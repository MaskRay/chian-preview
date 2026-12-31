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

// The lists of template parameters whose arguments a tree needs: bit d for the one at depth d. UsesFrame: it names
// something that a function declares. Trees with 0 mean the same wherever they are read.
using DepthMask = uint32_t;
constexpr DepthMask UsesFrame = 1u << 31;
// There is an error in it, which was reported: then it is as if it depended on parameters that nobody knows.
constexpr DepthMask HasError = 1u << 30;
// It names a pack that nothing in it expands. Only the parser asks.
constexpr DepthMask HasPack = 1u << 29;
inline DepthMask listAt(unsigned depth) { return 1u << (depth < 28 ? depth : 28); }
inline DepthMask listsBelow(unsigned depth) { return (1u << (depth < 29 ? depth : 29)) - 1; }

// The first token of a tree, the last one, and the one that messages point to. The numbers count from the first token
// of the declaration at namespace scope that the tree is in, so that an edit in front of that changes nothing here.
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
  // Also a static member, a structured binding and a parameter of a function.
  Variable,
  Field,
  Function,
  // tree: a TemplateTree.
  Template,
  // Parameters of templates.
  TypeParam,
  ValueParam,
  TemplateParam,
  // using A::f. The declarations are those of target, or the ones that the instance finds.
  Using,
  // Several first declarations from different scopes: set.
  Set,
  // Of a declaration with an error: whatever names it fails without a message.
  Invalid,
};

// One declared name.
struct Symbol {
  // What most symbols do not have.
  struct Rare {
    ShortSpan<Symbol *const> set;
    // Using, unless the name depends on parameters. A name in a union without a name, seen from the scope around it:
    // the one inside, and the class that has it.
    Symbol *target = nullptr;
    ClassTree *through = nullptr;
    // Using: the class that has the target, if it is a member of one that depends on nothing.
    Class *target_class = nullptr;
    FunctionTree *function = nullptr;
  };

  SymbolKind kind;
  Access access = Access::Public;

private:
  // The member of the union that is valid.
  enum : uint8_t { HasFunction, HasMembers, HasRare } holds = HasFunction;

public:
  // It has another entity in each instance: declared in a template.
  bool is_templated : 1 = false;
  // Only lookup by the types of arguments finds it, and friends.
  bool is_hidden : 1 = false;
  // The class in its own scope.
  bool is_injected : 1 = false;
  // It has a slot in the frame of the function `function`; otherwise members have one in their class.
  bool is_local : 1 = false;
  // A parameter that stands for several.
  bool is_pack : 1 = false;
  // A variable whose type or value has an error.
  bool is_broken : 1 = false;
  // Its number in the class, the frame or the list of template parameters.
  uint32_t slot = 0;
  // How many lists of template parameters are around it; that of a template parameter does not count.
  uint32_t depth = 0;
  // Larger for later declarations.
  uint32_t order = 0;
  Identifier *name = nullptr;
  Scope *scope = nullptr;
  // The declaration of the name in the scope before this one.
  Symbol *prev = nullptr;
  DeclTree *tree = nullptr;
  // What it stands for if it is not templated and somebody has asked.
  hir::Decl *entity = nullptr;

private:
  union {
    FunctionTree *function_tree = nullptr;
    Scope *namespace_scope;
    // Copies of the symbol share it.
    const Rare *rare;
  };

public:
  // Local.
  FunctionTree *function() const {
    return holds == HasFunction ? function_tree : holds == HasRare ? rare->function : nullptr;
  }
  // Namespace.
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
  // A copy that can be changed.
  Rare &ownRare(Arena &arena) {
    assert(holds != HasMembers);
    Rare *own = arena.create<Rare>(holds == HasRare ? *rare : Rare());
    if (holds != HasRare)
      own->function = function_tree;
    rare = own, holds = HasRare;
    return *own;
  }
};

// What a using-declaration names, unless that depends on parameters.
inline Symbol *targetOf(Symbol *s) {
  while (s && s->kind == SymbolKind::Using && s->target())
    s = s->target();
  return s;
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
  // Of the using-directive, or 0 for an inline namespace.
  uint32_t order;
};

struct Waiting;

struct Scope {
  // What most scopes do not have.
  struct Rare {
    // Namespace.
    Symbol *symbol = nullptr;
    hir::NamespaceDecl *entity = nullptr;
    // Entered again by the name of a declaration, "void A::f()": the scope whose names it shows.
    Scope *real = nullptr;
    // Then, for an explicit specialization, "template <> void A<int>::f()": the instance, which knows its bases.
    struct Class *instance = nullptr;
    ArenaList<Nominated> nominated = {};
  };
  static const Rare no_rare;

  enum Kind : uint8_t { Namespace, Class, Enum, TemplateParams, Params, Block } kind;
  // Namespace.
  bool is_inline = false;
  // Block: that of a function or statement whose parameters or condition are in the scope around it.
  bool is_body = false;
  // Params: some of waitingParams() have a name but no symbol.
  bool has_waiting_params = false;
  // Names to the newest declarations. Open addressing; the size is a power of two. In a namespace also templates and
  // functions that only friend declarations have named, as hidden symbols.
  uint32_t count = 0;
  ShortSpan<Symbol *> table = {};
  Scope *parent = nullptr;
  // Class, Enum.
  DeclTree *owner = nullptr;
  // Namespace: declarations that were not read yet.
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
  // Without those that wait.
  Symbol *findKnown(const Identifier *name) const {
    if (!count)
      return nullptr;
    for (uint32_t i = slotOf(name);; i = (i + 1) & (table.size() - 1))
      if (!table[i] || table[i]->name == name)
        return table[i];
  }
  void add(Symbol &s, Arena &arena);
  // There is an older one of the name.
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
  // One of them: a type, a value, or the name of a template (which can be that of a type parameter as well).
  TypeTree *type = nullptr;
  ExprTree *value = nullptr;
  NameTree *tmpl = nullptr;
  bool is_expansion = false;
  // Its first token.
  uint32_t first = 0;
};

// A name with everything in front of it: A<int>::template b<T>.
struct NameTree {
  // What most names do not have.
  struct Rare {
    ShortSpan<const ArgTree> args = {};
    // What is before the last "::", or null; or a type that is no name: decltype(x)::.
    NameTree *scope = nullptr;
    TypeTree *scope_type = nullptr;
    // What a conversion function converts to, or a destructor destroys.
    TypeTree *type = nullptr;
    // The class that has the symbol, unless it is one around the name.
    Class *in = nullptr;
    // A class around the name that has a base which only the analysis knows. That may have the name, too.
    ClassTree *local_class = nullptr;
  };
  static const Rare no_rare;

  Extent extent;
  DepthMask mask = 0;
  // Declarations with a larger number are not visible.
  uint32_t order = 0;
  bool is_global : 1 = false;
  bool has_args : 1 = false;
  // After "typename".
  bool is_typename : 1 = false;
  // "template" is in front of it.
  bool has_template_keyword : 1 = false;
  // Called, and nothing in the call depends on parameters: instances find no functions that come later.
  bool has_known_operands : 1 = false;
  // No symbol, but the template of the instance that a function makes has a type with the name.
  bool is_type_of_pattern : 1 = false;
  bool is_array_operator : 1 = false;
  // Only the class local_class can have it, as no arguments follow.
  bool is_member_or_missing : 1 = false;
  FunctionKind function_kind = FunctionKind::Plain;
  Tok op = Tok::Eof;
  // Null for the scope of "::x", see is_global. Constructors, conversions and operators have names as "{ctor}",
  // "operator type" and "operator+".
  Identifier *id = nullptr;
  // The newest declaration that the name finds where it is written, or null: the scope depends on parameters, or
  // nothing has the name yet and only the types of arguments can find it.
  Symbol *symbol = nullptr;
  // Where it is written: for functions that later instances find, and for messages.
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
  // A copy that can be changed.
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
  // element, of the following ones.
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
  // Of a deduced class: name is that of the template.
  Deduced,
  // T...[value]; element: T.
  PackElement,
  // value: the width. Not supported, but only an error where the type is needed.
  BitInt,
};

// What an attribute says. The arguments are read as the attribute needs them.
struct AttributeTree {
  Extent extent;
  // Null without a scope.
  const Identifier *scope = nullptr;
  Identifier *name = nullptr;
  // Null for one that is not known.
  const hir::AttributeRule *rule = nullptr;
  // A type as the only argument.
  TypeTree *type = nullptr;
  // A first argument that is only a word.
  const Identifier *word = nullptr;
  ShortSpan<ExprTree *const> args = {};
  DepthMask mask = 0;
  bool in_brackets = false, is_alignas = false;
  // "..." is behind the type.
  bool is_expansion = false;
  // From #pragma clang attribute: what the extents count from, instead of the declaration.
  const Token *base = nullptr;
  // That it can stand here was checked.
  bool is_placed = false;
  hir::WrittenAttribute written() const { return {scope ? scope->name : "", name->name, in_brackets}; }
};
using AttributeTrees = ShortSpan<const AttributeTree>;

struct FunctionTypeTree {
  ShortSpan<ParamTree *const> params = {};
  bool is_variadic = false;
  // The last ones of `params` that have ParamTree::sized.
  uint8_t num_sizes = 0;
  // C: f(), and f(a, b) with the types of the parameters behind it.
  bool has_prototype = true;
  uint8_t quals = 0, ref_qualifier = 0;
  // noexcept, throw() or noexcept(value); throw(X). In a class the value is read behind it.
  bool has_noexcept : 1 = false, is_empty_throw : 1 = false, may_throw : 1 = false, is_noexcept_waiting : 1 = false;
  // The result is behind the arrow.
  bool has_trailing_result = false;
  // C: __attribute__((noreturn)) behind the parameters.
  bool is_noreturn = false;
  // Those of throw(X), empty for throw(...).
  ShortSpan<const ArgTree> thrown = {};
  ExprTree *noexcept_value = nullptr;
  bool isNoexcept() const { return has_noexcept && !noexcept_value && !is_noexcept_waiting; }
  // False if only the analysis can tell.
  bool saysSame(const FunctionTypeTree &t) const {
    return has_noexcept == t.has_noexcept && !noexcept_value && !t.noexcept_value && thrown.empty() && t.thrown.empty();
  }
  ExprTree *requires_clause = nullptr;
  // F f; where F stands for a function type, which only the analysis takes apart.
  const TypeTree *named = nullptr;
  // The function that the parameters are of, also if the type is only that of a pointer.
  FunctionTree *tree = nullptr;
};

struct TypeTree {
  TypeTreeKind kind;
  TypeKind builtin = TypeKind::Void;
  uint8_t quals = 0;
  // Of Typeof and TypeofType: without qualifiers.
  bool is_unqualified : 1 = false;
  // Atomic: _Atomic(T) type specifier, not the _Atomic qualifier.
  bool is_atomic_specifier : 1 = false;
  // Array: [*], and the qualifiers in [const n], which are those of the pointer.
  bool is_star : 1 = false;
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
  // The type if it depends on nothing and somebody has asked.
  mutable QualType known;
  AttributeTrees attributes() const {
    return kind == TypeTreeKind::Qualified ? AttributeTrees(first_attribute, num_attributes) : AttributeTrees();
  }
};

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

enum class ExprKind : uint8_t {
  // Of an error that was reported.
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
  // A name of a concept with arguments is a Name.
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
  // Has the slots of the parameters: they are in a frame of their own.
  FunctionTree *tree = nullptr;
  std::span<ParamTree *const> params = {};
  std::span<const Requirement> requirements = {};
};

struct GenericChoice {
  // Null: default.
  TypeTree *type;
  ExprTree *value;
};

// Whether the kind has operands or a list: all but literals, names and those with one part of another kind.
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
    // A Designated has a word or, if there is a b, a c.
    ExprTree *c;
    // Of __func__: the one whose body it is in, or null.
    const FunctionTree *function;
    // Of macOS, see parseMacOSVersion(), or 0 for any.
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
  // What most declarations do not have.
  struct Rare {
    AttributeTrees attributes = {};
    // Of a function: the number of those from #pragma clang attribute in Unit::pushed_attributes.
    uint32_t pushed_attributes = 0;
    // The number of the pragma pack that is valid here.
    uint32_t pack = 0;
    // Of functions, variables, classes and enumerations: the name if it has a scope or arguments.
    NameTree *qualified = nullptr;
    // Of functions and variables.
    std::string_view asm_name;
    DeclTree *next_declaration = nullptr;
    // Conversion functions: the type.
    TypeTree *converted = nullptr;
  };
  static const Rare no_rare;

  const DeclTreeKind kind;
  bool is_templated = false;
  Access access = Access::Public;
  // Those of the open pragma or namespace.
  hir::Visibilities visibility;
  // How many lists of template parameters are around it.
  uint32_t depth = 0;
  Extent extent;
  // The first token of the declaration at namespace scope that has it.
  uint32_t base = 0;
  // Null for those without a name.
  Symbol *symbol = nullptr;
  Identifier *name = nullptr;
  // Where its names are looked up.
  Scope *scope = nullptr;
  // Copies of the tree share it.
  const Rare *rare = &no_rare;

  AttributeTrees attributes() const { return rare->attributes; }
  uint32_t pushed_attributes() const { return rare->pushed_attributes; }
  uint32_t pack() const { return rare->pack; }
  NameTree *qualified() const { return rare->qualified; }
  std::string_view asm_name() const { return rare->asm_name; }
  // A copy that can be changed.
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

// The words in front of a declarator.
struct Specifiers {
  Extent extent;
  Storage storage = Storage::None;
  // One of thread_local and __thread.
  bool is_thread = false, may_run_code = false;
  bool is_inline = false, is_noreturn = false, is_constexpr = false, is_consteval = false, is_constinit = false;
  bool is_virtual = false, is_explicit = false, is_friend = false, is_mutable = false, is_extern_c = false;
  AttributeTrees attributes = {};
  TypeTree *type = nullptr;
  ExprTree *explicit_value = nullptr;
  // One of constexpr, consteval and constinit, or Eof.
  Tok constantWord() const {
    return is_constexpr ? Tok::Constexpr : is_consteval ? Tok::Consteval : is_constinit ? Tok::Constinit : Tok::Eof;
  }
  // Whether it has no storage class and nothing else that a type name can not have.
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
  // One, or those in parentheses. A list in braces is a BracedList.
  ShortSpan<ExprTree *const> init = {};
  InitStyle style = InitStyle::None;
  // Parser::hasKnownType, for a placeholder.
  mutable bool is_type_examined : 1 = false, has_known_type : 1 = false;
  // The variable of a range-for whose type, written or that of the elements, is the same in all instances.
  bool is_known_element : 1 = false;
  explicit ValueTree(DeclTreeKind kind) : DeclTree(kind) {}
};

// Not a parameter.
struct VariableTree : ValueTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Variable || k == DeclTreeKind::Field; }
  // Its definition, which can be this one.
  VariableTree *definition = nullptr;
  // Field.
  ExprTree *bit_width = nullptr;
  // A union without a name outside of classes: variables for its members. Their Symbol::target is the member.
  ShortSpan<Symbol *const> anonymous_members = {};
  VariableTree *next_declaration() const { return static_cast<VariableTree *>(rare->next_declaration); }
  explicit VariableTree(DeclTreeKind kind = DeclTreeKind::Variable) : ValueTree(kind) {}
};

struct ParamTree : ValueTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Param; }
  bool is_pack = false;
  // "this X x".
  bool is_object = false;
  uint32_t list_depth = 0;
  // Of its symbol, which is created only if something names it.
  uint32_t order = 0;
  // Not written: it has the size of the object that this parameter with pass_object_size points to.
  const ParamTree *sized = nullptr;
  ParamTree() : ValueTree(DeclTreeKind::Param) {}
};
// pass_object_size or pass_dynamic_object_size of a parameter, or null.
const AttributeTree *sizeAttribute(const ParamTree &p);
// Those that are written at a parameter; an array has them at the elements.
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
  // Of kind Function, perhaps in others: the declarator of a typedef of a function has none.
  TypeTree *type = nullptr;
  ShortSpan<ParamTree *const> params = {};
  // Parameters, and everything that blocks declare.
  uint32_t num_slots = 0;
  ShortSpan<const MemberInitTree> inits = {};
  // Names in the body see the declarations before this number.
  uint32_t order = 0;
  // The body is not read yet: its first token.
  uint32_t body_token = 0;
  // The first co_await, co_yield or co_return in the body, which make it that of a coroutine, or 0.
  uint32_t coroutine_token = 0;
  // Nor will it be before somebody asks Unit::readBody() for it.
  bool is_body_waiting = false;
  // An instance has no error in it, and left out no part of it.
  bool is_checked = false;
  // The body names a consteval function, or one whose body does.
  bool names_consteval = false;
  FunctionKind function_kind = FunctionKind::Plain;
  Tok op = Tok::Eof;
  bool is_array_operator = false;
  bool is_static = false, is_override = false, is_final = false, is_pure = false;
  // It has the attribute overloadable, and so no plain name.
  bool is_overloadable = false;
  bool is_deleted = false, is_defaulted = false;
  bool is_definition = false, has_function_try = false;
  // There is one in the declaration or the body, which was reported.
  bool has_error = false;
  // "auto" in the parameters makes it a template.
  bool is_guide = false;
  StmtTree *body = nullptr;
  Scope *body_scope = nullptr;
  // Classes in it, and lambdas.
  ClassTree *owner = nullptr;
  // The declaration with the body, which can be this one.
  FunctionTree *definition = nullptr;
  Scope *params_scope = nullptr;
  TypeTree *converted() const { return rare->converted; }
  FunctionTree *next_declaration() const { return static_cast<FunctionTree *>(rare->next_declaration); }
  FunctionTree() : DeclTree(DeclTreeKind::Function) {}
  // Of a member: whether it has no object, or an explicit one.
  bool isStaticMember() const {
    return is_static || (!params.empty() && params[0]->is_object) ||
           (function_kind == FunctionKind::Operator && (op == Tok::New || op == Tok::Delete));
  }
};
// The parameters behind these get their symbols at once, so that a lookup compares few names.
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
  // Its bases are being looked at, which can lead to it again: struct A : B {}; struct B : A {};
  bool is_searched = false;
  // struct S; that names one that is there already, or is only used.
  bool is_elaborated = false;
  // There are definitions of friend functions in it.
  bool defines_friends = false;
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
  // The template that it is the pattern of.
  TemplateTree *tmpl = nullptr;
  // The function that it is local to.
  FunctionTree *function = nullptr;
  LambdaTree *lambda = nullptr;
  // Of an explicit specialization that is in no template.
  Class *specialized = nullptr;
  // The explicit specializations in it of its member templates.
  ArenaList<TemplateTree *> specializations = {};
  // C23: the symbol of the first definition, whose type it has. This one only has to be the same.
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
  // C23: the symbol of the first definition, whose type it has. This one only has to be the same.
  Symbol *repeated = nullptr;
  EnumTree() : DeclTree(DeclTreeKind::Enum) {}
};

struct TypedefTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::Typedef; }
  TypeTree *type = nullptr;
  // A class or enumeration without a name gets this one.
  DeclTree *unnamed = nullptr;
  TypedefTree() : DeclTree(DeclTreeKind::Typedef) {}
};

struct TemplateParamTree : DeclTree {
  static bool isKind(DeclTreeKind k) { return k == DeclTreeKind::TemplateParam; }
  SymbolKind param_kind = SymbolKind::TypeParam;
  bool is_pack = false;
  // "auto" as the type of a parameter of a function.
  bool is_invented = false;
  // Type: the concept in front of it.
  NameTree *constraint = nullptr;
  // Value: its type.
  TypeTree *type = nullptr;
  // Template: its own parameters.
  std::span<TemplateParamTree *const> params = {};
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
  // What it is a template of: a class, function, variable or typedef. Of a concept: value.
  DeclTree *pattern = nullptr;
  ExprTree *value = nullptr;
  // The arguments behind the name: a partial specialization, or without parameters an explicit one.
  bool is_specialization = false;
  // The empty list is that of the class around: template <> void A<int>::f() {}
  bool is_member = false;
  // template <> template <class T> void A<int>::f(T); A template, or a partial specialization, that replaces the one of
  // the instance.
  bool is_member_specialization = false;
  // The type of a parameter is more than an integer or a pointer, so it can be a wrong one; or a member of a class,
  // which can be private.
  bool has_class_param = false;
  // There is an error in the list of parameters, so it can have another number of them.
  bool has_param_error = false;
  std::span<const ArgTree> args = {};
  Symbol *primary = nullptr;
  // The declaration in front of this one. The first one has the last one, too, and the partial specializations.
  TemplateTree *previous = nullptr, *last = nullptr, *definition = nullptr;
  ArenaList<TemplateTree *> partials = {};
  // Class: its deduction guides.
  ArenaList<TemplateTree *> guides = {};
  TemplateTree() : DeclTree(DeclTreeKind::Template) {}
};

// What declares the symbol, or what it is a template of: null for a concept.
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
// f() and f(void) are the only ones whose numbers of parameters differ, except for declarations by a typedef.
inline bool mayHaveSameParams(const FunctionTree &a, const FunctionTree &b) {
  return a.params.size() == b.params.size() || a.params.size() + b.params.size() == 1 || a.type->function->named ||
         b.type->function->named;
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
  // One of them; a function or class template is a TemplateTree.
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
  // A class, or a function or variable with its declarator.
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
  // What it names, or null with an initializer.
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
  // Has the slots of the variables that captures with an initializer declare, in a frame of their own between the one
  // around the lambda and the class. Null without such.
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
  bool is_goto = false, is_basic = false;
};

// Of "template for": the loop variable and the body are in a list of template parameters of their own, which has
// nothing but the number of the element.
struct ExpansionTree {
  const FunctionTree *function;
  // Of the list.
  uint32_t depth;
  // Of what the statement declares.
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
  // A return statement with the attribute musttail.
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
