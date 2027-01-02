//===- Decl.h - What names stand for ----------------------------*- C++ -*-===//
#pragma once

#include "HIR/Type.h"
#include <optional>

namespace lamvil::hir {
class Body;
struct Function;
struct Template;
struct DeclScope;
enum class NodeId : uint32_t { None = ~0u };

enum class DeclKind : uint8_t {
  Typedef,
  Variable,
  Function,
  EnumConstant,
  Field,
  Label,
  Record,
  Enum,
  Namespace,
  // Another name for a declaration in a scope: a using-declaration or the alias of a namespace.
  Using,
  Template,
  // A parameter of a template that is a value, in an instantiation.
  Value,
  // A parameter or variable that stands for several; the names in an expansion are its elements.
  Pack,
};
enum class Access : uint8_t { Public, Protected, Private };
enum class Storage : uint8_t { None, Extern, Static, Auto, Register, Typedef };
enum class Linkage : uint8_t { None, Internal, External };
enum class TLSKind : uint8_t { None, GeneralDynamic, LocalDynamic, InitialExec, LocalExec };
// None if there is no model `name`.
TLSKind tlsKindOf(std::string_view name);

struct Decl {
  DeclKind kind;
  SourceLoc loc = 0;
  // Null if it has none.
  Identifier *name = nullptr;
  QualType type;

  // C++
  Access access = Access::Public;
  // Only friends of it know the name, and lookup by the types of arguments.
  bool is_hidden = false;
  // While a list is made that has each declaration once.
  bool is_listed = false;
  // The token that declares it: names in templates and delayed bodies do not see what comes after them.
  uint32_t order = 0;
  // What it is a member of; null for locals and everything in C.
  DeclScope *scope = nullptr;
};

template <class T>
concept DeclType = std::is_base_of_v<Decl, T>;

// A cast to what the kind of the declaration says, which builds with asserts check. Null stays null.
template <DeclType T> T *as(Decl *d) {
  assert(!d || T::isKind(d->kind));
  return static_cast<T *>(d);
}
template <DeclType T> const T *as(const Decl *d) { return as<T>(const_cast<Decl *>(d)); }
template <DeclType T> T &as(Decl &d) { return *as<T>(&d); }
template <DeclType T> const T &as(const Decl &d) { return *as<T>(&d); }

// A namespace, class or enumeration as the place of its members.
struct DeclScope {
  enum Kind : uint8_t { Namespace, Class, Enum } kind = Namespace;
  DeclScope *parent = nullptr;
  Decl *owner = nullptr;
};

struct NamespaceDecl : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Namespace; }
  DeclScope members;
  bool is_inline = false;
  // Its name does not leave the file.
  bool is_internal = false;
  std::span<const std::string_view> abi_tags;
};

struct UsingDecl : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Using; }
  Decl *target = nullptr;
};

struct ValueDecl : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Value; }
  TemplateArg arg;
};

struct PackDecl : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Pack; }
  std::span<Decl *> elements;
  // Parameters of a function.
  bool is_variable = false;
};

// ELF's numbers + 1, or 0, from an attribute, a pragma or a namespace, but not from the class around it.
struct Visibilities {
  // Of a function or variable; of a class: for its members.
  uint8_t symbols = 0;
  // Of a type: for its tables, and where it is a template argument.
  uint8_t type = 0;
};

// What an instantiation was made from.
struct Instance {
  const struct Template *from = nullptr;
  std::span<const TemplateArg> args;
  // Of the template or the partial specialization that has the definition.
  const struct Template *pattern = nullptr;
  // How many instances led to this one, each using the next.
  uint32_t depth = 0;
  bool is_explicit_specialization = false, is_explicit_instantiation = false;
  // "extern template": another file has it.
  bool is_extern = false;
  // The explicit instantiation or specialization has the attribute "visibility"; one of "visibility" and
  // "type_visibility".
  bool has_visibility = false, has_type_visibility = false;
};

struct EnumConstant : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::EnumConstant; }
  __int128 value;
};

struct Field : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Field; }
  // Of the storage unit in which a bit-field was declared.
  uint64_t offset = 0;
  // From the beginning of the record.
  uint64_t bit_offset = 0;
  uint32_t bit_width = 0, index = 0;
  bool is_bit_field = false;
  // A record without a name, whose fields are found in the one that has it.
  bool is_anonymous = false;
  // In bytes; 0 if there is no attribute.
  uint32_t align = 0;
  bool is_packed = false;
  // Bit-field: the integer that an access reads and writes. Size 0: more than 8 bytes.
  uint64_t unit_offset = 0;
  uint32_t unit_size = 0;
  bool is_mutable = false, is_no_unique_address = false;
  // The attribute counted_by_or_null: a null pointer has no elements.
  bool counted_by_or_null = false;
  // The argument of the attribute counted_by or counted_by_or_null, or null: the member that has the number of the
  // elements of this array, or of those that this pointer points to.
  const Identifier *counted_by = nullptr;
};

struct BaseClass {
  Record *record;
  bool is_virtual;
  Access access;
  // Virtual ones: in an object that is no part of another.
  uint64_t offset;
  // In a class made from a template: which one it is depends on the arguments. Plain names do not look into it.
  bool is_dependent = false;
};

// A virtual base, direct or not.
struct VirtualBase {
  Record *record;
  uint64_t offset;
  // Of the entry with its offset in the virtual table, from the address point in bytes.
  int64_t vbase_offset;
};

// What a lambda keeps of the function around it.
struct Capture {
  // Null for this.
  const struct Variable *variable;
  Field *field;
  bool is_this;
};

struct Record : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Record; }
  // `loc` of the definition, or 0. `loc` itself is that of the first declaration.
  SourceLoc definition_loc = 0;
  bool is_union = false, is_complete = false, is_being_defined = false;
  bool is_transparent_union = false, may_alias = false, has_const_field = false;
  // Also in a field that is a class.
  bool has_flexible_array = false;
  uint64_t size = 0;
  uint32_t align = 1;
  std::span<Field *> fields;
  // For lowering: the number + 1 of its description.
  mutable uint32_t tbaa = 0;

  // C++
  DeclScope members;
  std::span<BaseClass> bases;
  std::span<VirtualBase> virtual_bases;
  // Without virtual bases and, unless it is a POD, without the padding at the end.
  uint64_t data_size = 0, nonvirtual_size = 0;
  uint32_t nonvirtual_align = 1;
  bool is_class_keyword = false, is_empty = false, is_polymorphic = false, is_abstract = false, is_final = false;
  // Has a pointer to a virtual table, its own or that of the primary base.
  bool is_dynamic = false;
  // A base, direct or not, is not public or has a using-declaration that is not.
  bool has_hidden_base = false;
  // Of C++03, for the layout.
  bool is_pod = true, is_aggregate = true, is_standard_layout = true, is_cxx11_standard_layout = true;
  bool has_reference_field = false, has_mutable_field = false, has_field_initializer = false;
  bool has_user_constructor = false, has_constexpr_constructor = false;
  // Copies are bytes; and values of it are passed in registers.
  bool is_trivially_copyable = true, is_passed_as_bytes = true;
  // The latter only because of the attribute trivial_abi, its own or that of a part.
  bool has_trivial_abi = false;
  bool has_trivial_default_constructor = true, has_trivial_destructor = true, has_trivial_copy = true;
  // One bit for each SpecialMember: has some that are trivial, some that are not. Deleted ones count.
  uint8_t trivial_members = ~0, nontrivial_members = 0;
  bool is_literal = true;
  bool is_lambda = false, is_local = false;
  // Of the instance of a template, when somebody has asked.
  mutable NameReach name_reach = NameReach::Unknown;
  // A lambda with something between [ and ].
  bool has_capture = false;
  bool is_packed = false, is_primary_virtual = false;
  // The base at offset 0 whose virtual table it shares, or null. A virtual one may be indirect.
  const Record *primary = nullptr;
  // The size of the largest empty class in it; two objects of one empty class have different addresses.
  uint32_t largest_empty = 0;
  std::span<Function *> virtual_functions;
  // Virtual consteval functions of its own, which are not in the table.
  std::span<Function *> immediate_functions;
  Function *destructor = nullptr;
  // The file that defines it has the virtual table; null: every file that needs it.
  const Function *key_function = nullptr;
  // Records and functions, or templates of them.
  std::span<const Decl *const> friends;
  const Instance *instance = nullptr;
  std::span<const std::string_view> abi_tags;
  Visibilities visibility;
  // See hir::visibilityLimits, for its members and for itself; 0 if nobody has asked.
  mutable uint8_t member_limits = 0, visibility_limits = 0;
  // The function that it is local to, and its number among those with the same name there. Lambdas: the number + 1.
  const Function *function = nullptr;
  uint32_t local_number = 0;
  // A lambda in a function that no other file has: its number is not that among those of the function.
  bool is_private_lambda = false;
  // Classes without a name in it, so far.
  uint32_t num_unnamed = 0;
  // Of a lambda.
  Function *call_operator = nullptr;
  // Of a generic one: the template, whose pattern call_operator is.
  struct Template *call_template = nullptr;
  std::span<const Capture> captures;
  // The member of the class template that it is an instance of.
  Record *member_of = nullptr;
  // Whether other files know it, and so its members.
  Linkage linkage = Linkage::External;
  // "template struct A<int>" does not instantiate its members.
  bool is_not_instantiated = false;
  // Conversion functions, also of bases, or other reasons to look for them.
  bool has_conversions = false;
  // The variable whose initializer it is in, for its name.
  const Decl *context = nullptr;
  // For lowering.
  mutable bool is_vtable_needed = false;

  // Who gets an object as an argument destroys it.
  bool isDestroyedByCallee() const { return has_trivial_abi && !has_trivial_destructor; }
};

struct Enum : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Enum; }
  // As Record::definition_loc.
  SourceLoc definition_loc = 0;
  bool is_complete = false, is_fixed = false;
  // C++: "enum class".
  bool is_scoped = false;
  Visibilities visibility;
  uint32_t align = 0;
  DeclScope members;
  QualType underlying;
  // C++: what a value is promoted to; null if it is as of the underlying type.
  QualType promoted;
  const Function *function = nullptr;
  uint32_t local_number = 0;
  std::span<const EnumConstant *const> constants;
};

struct Label : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Label; }
  // The scope that it is in, see Body::scopes.
  uint32_t scope = 0;
  bool is_defined = false, is_address_taken = false;
  // A goto may lead to it.
  bool is_used = false;
  // For lowering.
  mutable uint32_t target = ~0u;
  // The innermost region that a jump may not enter, see Parser::protect.
  uint32_t region = 0;
  // How many nodes the body had at the first goto in front of the label.
  uint32_t first_goto = ~0u;
  // Its address: the number + 1 among the labels of the function whose address is taken.
  uint32_t number = 0;
};

// What attributes say about a function or a variable.
struct AttributeFlags {
  uint32_t align = 0;
  bool packed : 1 = false, may_alias : 1 = false, transparent_union : 1 = false;
  bool weak : 1 = false, used : 1 = false, retain : 1 = false, unused : 1 = false, common : 1 = false,
              no_common : 1 = false;
  bool always_inline : 1 = false, no_inline : 1 = false, gnu_inline : 1 = false, is_noreturn : 1 = false,
                       cold : 1 = false, no_stack_protector : 1 = false, no_instrument_function : 1 = false;
  bool is_const : 1 = false, is_pure : 1 = false, is_malloc : 1 = false, returns_twice : 1 = false, nothrow : 1 = false;
  bool is_constructor : 1 = false, is_destructor : 1 = false, fallthrough : 1 = false;
  // The library of its definition may lack it: weak_import, or availability in a newer version of macOS.
  bool weak_import : 1 = false;
  bool mayBeNull() const { return weak || weak_import; }
  // It names instructions; not all processors have some of them.
  bool is_target : 1 = false, needs_extension : 1 = false;
  // The extensions that the attribute target turns on, as bits of X86Features.h.
  uint32_t x86_features = 0;
  bool no_strict_aliasing : 1 = false;
  // exclude_from_explicit_instantiation
  bool is_not_instantiated : 1 = false;
  // internal_linkage; what has it also has that linkage.
  bool is_internal : 1 = false;
  bool no_unique_address : 1 = false, trivial_abi : 1 = false, no_destroy : 1 = false;
  // require_constant_initialization
  bool is_constinit : 1 = false;
  // For -ftrivial-auto-var-init=zero.
  bool is_uninitialized : 1 = false;
  // ELF's number + 1; the same if an attribute says it, not a pragma or a namespace. That of the class is not here.
  uint8_t visibility = 0, own_visibility = 0;
  uint8_t type_visibility = 0;
  // Those of a declaration that has these attributes, where others have `outer`.
  Visibilities visibilitiesIn(Visibilities outer) const {
    const uint8_t v = visibility ? visibility : outer.symbols;
    return {v, type_visibility ? type_visibility : visibility ? visibility : outer.type};
  }
  TLSKind tls_model = TLSKind::None;
  // For the parser: a set of what cannot stand with others.
  uint32_t exclusive = 0;
};

// What few entities have.
struct RareAttributes {
  // enable_if: the condition in the array of tokens or 0, and the hash of its text.
  uint32_t enable_if_token = 0, enable_if_hash = 0;
  std::span<const std::string_view> abi_tags;
  uint32_t constructor_priority = 65535, destructor_priority = 65535;
  // Of the initialization of a variable.
  uint32_t init_priority = 65535;
  // The alias is a function that returns the address.
  bool is_ifunc = false;
  // The static name stands for `alias`, a symbol that other files may define.
  bool is_weakref = false;
  // disable_tail_calls: for the calls in the function; not_tail_called: for calls of it.
  bool disable_tail_calls = false, not_tail_called = false;
  // alloc_size: the numbers of the parameters with the size and the count, from 1 with `this`; 0 for none.
  uint8_t alloc_size = 0, alloc_count = 0;
  std::string_view section, alias, asm_name;
  Function *cleanup = nullptr;

  bool hasAny() const {
    return enable_if_token || !abi_tags.empty() || constructor_priority != 65535 || destructor_priority != 65535 ||
           init_priority != 65535 || !section.empty() || !alias.empty() || !asm_name.empty() || cleanup ||
           disable_tail_calls || not_tail_called || alloc_size;
  }
};
inline constexpr RareAttributes no_rare_attributes;

// What the parser reads.
struct Attributes : AttributeFlags, RareAttributes {
  // One more than the token of the first alignas, or 0.
  uint32_t alignas_token = 0;
  // Of a namespace, without arguments: the tag is its name.
  bool is_abi_tag = false;
  // The size of a vector in bytes or the number of its elements, which may depend on parameters.
  const TemplateArg *vector_size = nullptr, *vector_count = nullptr;
  // What `vector_count` is for; None for ext_vector_type.
  NeonKind neon = NeonKind::None;
  // The type that attribute mode asks for.
  std::string_view mode;
  // Of preserve_none, ms_abi, sysv_abi or cdecl.
  std::optional<CallConv> convention;
  // Type::no_cf_check
  bool no_cf_check = false;
  // Field::counted_by and counted_by_or_null.
  bool counted_by_or_null = false;
  const Identifier *counted_by = nullptr;
  // The message, perhaps an empty one.
  std::optional<std::string_view> unavailable;
};

struct EntityAttributes : AttributeFlags {
  // Entities can share it.
  const RareAttributes *rare = &no_rare_attributes;
  // A copy that can be changed.
  RareAttributes &ownRare(Arena &arena) {
    auto *own = arena.create<RareAttributes>(*rare);
    rare = own;
    return *own;
  }
  void assign(const Attributes &a, Arena &arena);
  // Adds those of another declaration.
  void merge(const Attributes &a, Arena &arena);
};

// Variables, parameters and functions.
struct Entity : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Variable || k == DeclKind::Function; }
  Linkage linkage = Linkage::None;
  bool is_defined = false;
  // Something that is emitted refers to it.
  mutable bool is_used = false;
  // For lowering: the number + 1 of its symbol.
  mutable uint32_t symbol = 0;
  EntityAttributes attrs;
  // C++: every file that needs it has a copy, and the linker keeps one.
  bool is_linkonce = false;
  // Its name is not mangled.
  bool is_extern_c = false;
  // For lowering: the number + 1 of the name in the object file.
  mutable uint32_t name_number = 0;
  const Instance *instance = nullptr;
};

// The member that a union at the offset in an object has; null: it has none.
struct ActiveMember {
  uint64_t offset;
  const Record *record;
  const Field *field;
};

struct Variable : Entity {
  static bool isKind(DeclKind k) { return k == DeclKind::Variable; }
  // What few variables have.
  struct Rare {
    // Members of unions without a name and structured bindings: what the name stands for.
    NodeId alias = NodeId::None;
    // The number of a temporary among those of `extended_by`, and how many this variable has.
    uint32_t temporary_number = 0, num_temporaries = 0;
    // The end of the elements that the initializer gives to a flexible array, or 0.
    uint64_t flexible_end = 0;
    // A temporary: the static variable that it lives as long as.
    Variable *extended_by = nullptr;
    // A thread_local variable of C++: returns its address when it is initialized.
    struct Function *thread_wrapper = nullptr;
    // A structured binding for an element of a tuple: the type of that, which this reference does not have.
    QualType tuple_element;
    // The object of structured bindings with a pack: the number of its first element, and how many it has.
    uint64_t first_in_pack = UINT64_MAX, pack_size = 0;
    // The number of the name that a part has.
    uint64_t nameOfPart(uint64_t i) const {
      return i < first_in_pack ? i : i < first_in_pack + pack_size ? first_in_pack : i + 1 - pack_size;
    }
    // An array with the bound that only the declaration in a block has.
    QualType block_type;
    // The argument of a template: of all unions in it that are no part of a member without a value. Sorted.
    std::span<const ActiveMember> active_members;
  };
  static const Rare no_rare;

  Storage storage = Storage::None;
  bool is_parameter = false, is_local = false;
  TLSKind tls = TLSKind::None;
  // A definition without an initializer at file scope.
  bool is_tentative = false;
  bool is_constexpr = false;
  // C++: a member of a class; inline; the object that holds a prvalue.
  bool is_static_member = false, is_inline = false, is_temporary = false;
  // A parameter that is the object: "this X x".
  bool is_object = false;
  // A temporary that lives as long as the reference that is bound to it.
  bool is_extended = false;
  // The initializer has to run before main or, in a function, once.
  bool has_dynamic_init = false;
  // The variable has constant destruction, so its destructor need not run.
  bool has_constant_destruction = false;
  // The function that does it is there.
  bool is_init_emitted = false;
  // It is in the place of the result.
  bool is_result = false;
  bool is_evaluating = false;
  // A structured binding, which a lambda captures without the rest of the object.
  bool is_binding = false;
  // A jump may pass the declaration. Not set for the jumps of Body::has_jump_into_block.
  bool is_bypassed = false;
  // Not the first "_" of its block: such variables have no name that can be used.
  bool is_repeated = false;
  // The scope that a local variable is in, and how many nodes the body had then.
  uint32_t local_scope = 0, first_node = 0;
  // Where the definition is, if it is not in a class. Compares with order.
  uint32_t definition = 0;
  // Of a parameter: how many lists of parameters are around it.
  uint32_t list_depth = 0;
  // Its number among the static variables with the name in the function, for the symbol.
  uint32_t local_number = 0;
  // The initializer of a variable that lives as long as the program, or None. In `body`.
  NodeId init = NodeId::None;
  // For lowering: the slot or address in the function.
  mutable uint32_t slot = ~0u;
  const Body *body = nullptr;
  // The function that a static local variable is in.
  const struct Function *function = nullptr;
  // Copies of the variable share it.
  const Rare *rare = &no_rare;

  NodeId alias() const { return rare->alias; }
  uint32_t temporary_number() const { return rare->temporary_number; }
  uint64_t flexible_end() const { return rare->flexible_end; }
  Variable *extended_by() const { return rare->extended_by; }
  Function *thread_wrapper() const { return rare->thread_wrapper; }
  QualType tuple_element() const { return rare->tuple_element; }
  QualType block_type() const { return rare->block_type; }
  std::span<const ActiveMember> active_members() const { return rare->active_members; }
  // A copy that can be changed.
  Rare &ownRare(Arena &arena) {
    Rare *own = arena.create<Rare>(*rare);
    rare = own;
    return *own;
  }
  void setFlexibleEnd(uint64_t end, Arena &arena) {
    if (end != flexible_end())
      ownRare(arena).flexible_end = end;
  }
};
inline constexpr Variable::Rare Variable::no_rare;

// Which kind of member, or of operator, a function is.
enum class FunctionKind : uint8_t { Plain, Constructor, Destructor, Conversion, Operator, Literal };

// The special members that a class can get without a declaration.
enum class SpecialMember : uint8_t {
  None,
  DefaultConstructor,
  CopyConstructor,
  MoveConstructor,
  CopyAssignment,
  MoveAssignment,
  Destructor,
};
// Its bit in Record::trivial_members and nontrivial_members.
inline uint8_t bitOf(SpecialMember kind) { return 1u << unsigned(kind); }
// Of a trivial class, as C++11 defines it.
inline bool isTrivial(const Record &r) {
  return r.is_trivially_copyable && (r.trivial_members & bitOf(SpecialMember::DefaultConstructor));
}
inline bool assigns(SpecialMember kind) {
  return kind == SpecialMember::CopyAssignment || kind == SpecialMember::MoveAssignment;
}

// Constructors and destructors have several bodies.
enum class Variant : uint8_t { Complete, Base, Deleting };

struct Function : Entity {
  static bool isKind(DeclKind k) { return k == DeclKind::Function; }
  // What few functions have.
  struct Rare {
    // Parameters that are packs, with their elements among params.
    std::span<PackDecl *const> packs;
    // For names: what it demands from template arguments. For an instance, that of its template has it.
    const struct EncodedConstraints *constraints = nullptr;
    // Lambdas: the operator has the conversion to a pointer, that has what the pointer leads to, and that the operator.
    Function *lambda_link = nullptr;
    // The constructor of a base that it stands for.
    Function *inherited = nullptr;
    // A conversion function to auto: that type, by which it is named. Set when the result is deduced.
    QualType written_result = {};
    // The class that declares it as a friend, if a constraint makes it another function for each instance of that.
    const Record *friend_of = nullptr;
    // A virtual destructor: what frees the object after it, and its DeleteFlags.
    Function *deallocate = nullptr;
    uint16_t deallocate_flags = 0;
    // What an explicit specialization was before: it has the constraints and the default arguments.
    // A declaration in a block: the one in front of it there, or the function.
    const Function *primary = nullptr;
  };
  static const Rare no_rare;

  FunctionKind function_kind = FunctionKind::Plain;
  SpecialMember special = SpecialMember::None;
  // Operator: which one; [] and () are the opening brackets, new[] and delete[] are New and Delete with is_array.
  Tok op = Tok::Eof;
  bool is_array_operator = false;
  bool is_inline = false;
  // A declaration has the keyword, or it is implicit: a hint for the inliner.
  bool has_inline_keyword = false;
  // Other files get a copy to call.
  bool is_extern_inline = false;
  // The same as the attribute gnu_inline sees it.
  bool is_gnu_external = false;
  // Defined by an inline definition that emits no symbol.
  bool is_available_externally = false;
  // The definition has a list of names instead of parameters. An earlier prototype then only converts arguments.
  bool is_old_style = false;
  // Also of one with an explicit object parameter.
  bool is_static_member = false, is_virtual = false, is_pure = false, is_final = false, is_override = false;
  bool is_explicit = false, is_deleted = false, is_defaulted = false, is_implicit = false;
  // Not by its first declaration: it is constexpr only if that says so.
  bool is_defaulted_later = false;
  // Generic lambdas and local classes in it can be read after it and use nodes of its body.
  bool keeps_body = false;
  // Its work is copying bytes or nothing.
  bool is_trivial = false;
  bool is_constexpr = false, is_consteval = false;
  // The type of the result is that of the first return statement.
  bool has_deduced_result = false;
  // Its body is being read or was; a deduced result is known then.
  bool is_body_parsed = false, is_body_pending = false;
  // C: in Unit::deferred.
  bool is_deferred = false;
  bool is_emitted = false, is_exception_known = false;
  // It initializes the variables of the file.
  bool is_initializer = false;
  // [basic.start.main]. With -ffreestanding, main is as any other function.
  bool is_main = false;
  // Only what the attribute enable_if says about the arguments.
  bool is_condition = false;
  // What the constraint says, once that is known.
  bool is_constraint_known = false, is_constraint_satisfied = false, is_constraint_pending = false;
  // The number of the builtin function with the same name; 0 if there is none.
  uint16_t builtin = 0;
  std::span<Variable *> params;
  Body *body = nullptr;
  // The class that it is a member of.
  Record *parent = nullptr;
  // A constraint after the parameters.
  bool has_requires_clause = false;
  // The parameter that every call must have; more have default arguments.
  uint32_t num_required = 0;
  // Bytes from the address point of the virtual table of its class.
  int32_t vtable_index = -1;
  SourceLoc first_loc = 0, body_loc = 0, end_loc = 0;
  // The object that it is called on.
  Variable *this_param = nullptr;
  // Copies of the function share it.
  const Rare *rare = &no_rare;

  std::span<PackDecl *const> packs() const { return rare->packs; }
  const EncodedConstraints *constraints() const { return rare->constraints; }
  Function *lambda_link() const { return rare->lambda_link; }
  Function *inherited() const { return rare->inherited; }
  Function *deallocate() const { return rare->deallocate; }
  unsigned deallocate_flags() const { return rare->deallocate_flags; }
  // An inherited constructor or the function of a lambda that converts to a pointer: the objects that it gets go on to
  // another function, which destroys them.
  bool passesParametersOn() const {
    return inherited() || (lambda_link() && lambda_link()->function_kind == FunctionKind::Operator);
  }
  // A copy that can be changed.
  Rare &ownRare(Arena &arena) {
    Rare *own = arena.create<Rare>(*rare);
    rare = own;
    return *own;
  }
  void setPacks(std::span<PackDecl *const> p, Arena &arena) {
    if (!p.empty() || !packs().empty())
      ownRare(arena).packs = p;
  }
  void setDeallocate(Function *f, unsigned flags, Arena &arena) {
    if (f || flags) {
      Rare &own = ownRare(arena);
      own.deallocate = f, own.deallocate_flags = flags;
    }
  }
  bool hasExplicitObject() const { return is_static_member && !params.empty() && params[0]->is_object; }
};
inline constexpr Function::Rare Function::no_rare;

// A parameter of a template.
struct TemplateParam {
  enum Kind : uint8_t { Type, Value, Template } kind = Type;
  bool is_pack = false;
  SourceLoc loc = 0;
  Identifier *name = nullptr;
  // Template.
  bool has_requires_clause = false;
  // Value: its type, which may depend on other parameters.
  QualType type;
  // Template: its own parameters.
  std::span<const TemplateParam> params;
  // Type, Value: the concept in front of the type or of its "auto", and the arguments behind that.
  const Decl *concept_decl = nullptr;
  std::span<const TemplateArg> concept_args;
  // Of a pack that goes through a pack of a template around it: one for each argument, no more and no less.
  bool is_fixed = false;
  std::span<const TemplateParam> elements = {};
  // "auto" as the type of a parameter of a function.
  bool is_invented = false;
};
using TemplateParams = std::span<const TemplateParam>;

struct Template : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Template; }
  enum Kind : uint8_t { Class, Function, Alias, Variable, Concept, Param } template_kind = Class;
  TemplateParams params;
  bool is_defined = false, is_union = false;
  // Class: deduction guides, linked by next_guide.
  Template *guides = nullptr, *next_guide = nullptr;
  // Function: with types that depend on the parameters. Class: the type inside of itself.
  hir::Function *function = nullptr;
  // A partial specialization: the primary template, and the arguments that it is for.
  Template *primary = nullptr;
  std::span<const TemplateArg> pattern;
  // Deduction shows whether these arguments fit.
  bool is_simple = false;
  // Param: its number as in TemplateParam types.
  uint64_t index = 0;
  // Param: T::template U, as the name of a type.
  QualType dependent;
  Visibilities visibility;
  // One of the parameters has a constraint; there is one behind the parameters.
  bool has_constraint = false, has_requires_clause = false;
  // Function: a deduction guide, or a constructor in the role of one.
  bool is_guide = false, is_implicit_guide = false, is_aggregate_guide = false;
  // Class: the constructors are among the guides.
  bool has_constructor_guides = false;
  enum Builtin : uint8_t { None, MakeIntegerSequence, TypePackElement, CommonType } builtin = None;
  std::span<const std::string_view> abi_tags;
  // The constructor template of a base that it stands for.
  Template *inherited = nullptr;
  // Function: as Function::Rare::friend_of.
  const Record *friend_of = nullptr;
};
// What a using-declaration names.
inline Decl *targetOf(Decl *d) {
  while (d && d->kind == DeclKind::Using)
    d = as<UsingDecl>(d)->target;
  return d;
}

// Functions, and templates of them.
inline bool isFunctionLike(const Decl *d) {
  d = targetOf(const_cast<Decl *>(d));
  return d && (d->kind == DeclKind::Function ||
               (d->kind == DeclKind::Template && as<Template>(d)->template_kind == Template::Function));
}

// Names a type that is no template.
inline bool isTypeLikeDecl(const Decl *d) {
  d = targetOf(const_cast<Decl *>(d));
  return d && (d->kind == DeclKind::Record || d->kind == DeclKind::Enum || d->kind == DeclKind::Typedef);
}
} // namespace lamvil::hir
