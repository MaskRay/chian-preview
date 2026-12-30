//===- Decl.h - What names stand for ----------------------------*- C++ -*-===//
#pragma once

#include "HIR/Type.h"

namespace lamvil::hir {
class Body;
struct Function;
struct Template;
struct DeclScope;
struct PendingMembers;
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

struct Decl {
  DeclKind kind;
  // The nesting of the scope that it was declared in last; 0 is the file.
  uint16_t depth = 0;
  SourceLoc loc = 0;
  // Null if it has none.
  Identifier *name = nullptr;
  QualType type;

  // C++
  Access access = Access::Public;
  // Only friends of it know the name, and lookup by the types of arguments.
  bool is_hidden = false;
  // A type of a scope that is found before others, so that "T" is the class inside of itself.
  bool is_injected = false;
  // While a list is made that has each declaration once.
  bool is_listed = false;
  // The token that declares it: names in templates and delayed bodies do not see what comes after them.
  uint32_t order = 0;
  // What it is a member of; null for locals and everything in C.
  DeclScope *scope = nullptr;
  // The next declaration with the same name in the scope: overloaded functions, or the type that a variable hides.
  Decl *next = nullptr;
};

// The names that a namespace, a class, an enumeration or the parameters of a template declare.
struct DeclScope {
  enum Kind : uint8_t { Namespace, Class, Enum, Template } kind = Namespace;
  // Parameters that a definition outside of its class templates gives new names: the old ones are not visible.
  bool replaces_parameters = false;
  // The nesting of the blocks around it.
  uint16_t depth = 0;
  DeclScope *parent = nullptr;
  Decl *owner = nullptr;
  // Open addressing; the size is a power of two.
  std::span<Decl *> table;
  uint32_t count = 0;
  // Namespaces whose names are visible here, too: using-directives, and those that are inline or have no name.
  struct Nominated {
    DeclScope *scope;
    // Of the using-directive, like Decl::order, or 0.
    uint32_t order = 0;
  };
  std::span<Nominated> nominated;
  // Declarations that are only read when a lookup finds their name, or null; Parser::find does it.
  PendingMembers *pending = nullptr;

  // What was read so far.
  Decl *findKnown(const Identifier *name) const {
    if (!count)
      return nullptr;
    for (uint32_t i = slotOf(name);; i = (i + 1) & (table.size() - 1))
      if (!table[i] || table[i]->name == name)
        return table[i];
  }
  // The place of the first declaration with the name.
  Decl *&slot(const Identifier *name, Arena &arena);

private:
  uint32_t slotOf(const Identifier *name) const {
    return uint32_t((reinterpret_cast<uintptr_t>(name) >> 3) * 0x9e3779b97f4a7c15 >> 32) & (table.size() - 1);
  }
};

struct NamespaceDecl : Decl {
  DeclScope members;
  bool is_inline = false;
  // Its name does not leave the file.
  bool is_internal = false;
  std::span<const std::string_view> abi_tags;
};

struct UsingDecl : Decl {
  Decl *target = nullptr;
  // Not a using-declaration, but one of a function or external variable in a block.
  bool is_block_external = false;
  // Not of the overloads that follow the target.
  bool is_single = false;
};

struct ValueDecl : Decl {
  TemplateArg arg;
};

struct PackDecl : Decl {
  std::span<Decl *> elements;
  // Parameters of a function.
  bool is_variable = false;
};

// What an instantiation was made from.
struct Instance {
  const struct Template *from = nullptr;
  std::span<const TemplateArg> args;
  // The parameters with their arguments as names.
  DeclScope *scope = nullptr;
  // Of the template or the partial specialization that has the definition.
  const struct Template *pattern = nullptr;
  // The arguments of its own parameters.
  std::span<const TemplateArg> pattern_args;
  // How many instances led to this one, each using the next.
  uint32_t depth = 0;
  bool is_explicit_specialization = false, is_explicit_instantiation = false;
  // "extern template": another file has it.
  bool is_extern = false;
};

struct EnumConstant : Decl {
  __int128 value;
};

struct Field : Decl {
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
  // The initializer that constructors use: "=" or "{", or 0.
  uint32_t init_token = 0;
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
  bool is_union = false, is_complete = false, is_being_defined = false;
  // Its bases and members are known, but not its layout and implicit members: it is not complete yet.
  bool has_names = false;
  bool is_transparent_union = false, may_alias = false, has_flexible_array = false, has_const_field = false;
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
  // A base, direct or not, that is not public.
  bool has_hidden_base = false;
  // Of C++03, for the layout.
  bool is_pod = true, is_aggregate = true, is_standard_layout = true;
  bool has_reference_field = false, has_mutable_field = false, has_field_initializer = false;
  // A template of constructors was not read yet.
  bool has_waiting_constructor = false;
  bool has_user_constructor = false, has_constexpr_constructor = false;
  // Copies are bytes; and values of it are passed in registers.
  bool is_trivially_copyable = true, is_passed_as_bytes = true;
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
  uint8_t visibility = 0;
  // What an attribute of its own says, or 0.
  uint8_t own_visibility = 0;
  // The declaration that is not defined yet begins at this token, for an instantiation or a member of one.
  uint32_t definition_token = 0;
  // The function that it is local to, and its number among those with the same name there. Lambdas: the number + 1.
  const Function *function = nullptr;
  uint32_t local_number = 0;
  // A lambda in a function that no other file has: its number is not that among those of the function.
  bool is_private_lambda = false;
  // A lambda in the initializer of a field or a default argument of a member: other files have it as well.
  bool is_lambda_of_class = false;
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
  // Of the special members that are not declared by the user.
  bool has_implicit_members = false;
  // The variable whose initializer it is in, for its name.
  const Decl *context = nullptr;
  // For lowering.
  mutable bool is_vtable_needed = false, is_vtable_defined = false;
};

struct Enum : Decl {
  bool is_complete = false, is_fixed = false, is_defined = false;
  // C++: "enum class".
  bool is_scoped = false;
  DeclScope members;
  QualType underlying;
  // C++: what a value is promoted to; null if it is as of the underlying type.
  QualType promoted;
  const Function *function = nullptr;
  uint32_t local_number = 0;
  std::span<const EnumConstant *const> constants;
};

struct Label : Decl {
  // The scope that it is in, see Body::scopes.
  uint32_t scope = 0;
  bool is_defined = false, is_address_taken = false;
  // A goto may lead to it.
  bool is_used = false;
  // For lowering.
  mutable uint32_t target = ~0u;
  // The innermost region that a jump may not enter, see Parser::protect.
  uint32_t region = 0;
  // Its address: the number + 1 among the labels of the function whose address is taken.
  uint32_t number = 0;
};

// What attributes say about a function or a variable.
struct AttributeFlags {
  uint32_t align = 0;
  bool packed = false, may_alias = false, transparent_union = false;
  bool weak = false, used = false, retain = false, unused = false, common = false, no_common = false;
  bool always_inline = false, no_inline = false, gnu_inline = false, is_noreturn = false, cold = false;
  bool is_const = false, is_pure = false, is_malloc = false, returns_twice = false, nothrow = false;
  bool is_constructor = false, is_destructor = false, fallthrough = false;
  // It names instructions; not all processors have some of them.
  bool is_target = false, needs_extension = false;
  bool no_strict_aliasing = false;
  // exclude_from_explicit_instantiation
  bool is_not_instantiated = false;
  bool no_unique_address = false, trivial_abi = false, no_destroy = false;
  // ELF's number + 1; the same if an attribute says it, not a pragma or the class.
  uint8_t visibility = 0, own_visibility = 0;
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
  std::string_view section, alias, asm_name;
  Function *cleanup = nullptr;

  bool hasAny() const {
    return enable_if_token || !abi_tags.empty() || constructor_priority != 65535 || destructor_priority != 65535 ||
           init_priority != 65535 || !section.empty() || !alias.empty() || !asm_name.empty() || cleanup;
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
  // The type that attribute mode asks for.
  std::string_view mode;
  // A list of what cannot stand everywhere.
  uint32_t noted = 0;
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
  // For lowering: the name in the object file.
  mutable std::string_view symbol_name;
  const Instance *instance = nullptr;
};

struct Variable : Entity {
  Storage storage = Storage::None;
  bool is_parameter = false, is_local = false;
  // A parameter that is an element of a pack.
  bool is_pack_element = false;
  // A structured binding for an element of a tuple whose type is no reference: this reference does not show.
  bool is_tuple_element = false;
  TLSKind tls = TLSKind::None;
  // A definition without an initializer at file scope.
  bool is_tentative = false;
  bool is_constexpr = false;
  // C++: a member of a class; inline; the object that holds a prvalue.
  bool is_static_member = false, is_inline = false, is_temporary = false;
  // A parameter that is the object: "this X x".
  bool is_object = false;
  // Its value can be used in constant expressions; it was looked for already.
  bool is_constant = false;
  // A temporary that lives as long as the reference that is bound to it.
  bool is_extended = false;
  // The initializer has to run before main or, in a function, once.
  bool has_dynamic_init = false;
  // The function that does it is there.
  bool is_init_emitted = false;
  // It is in the place of the result.
  bool is_result = false;
  bool is_evaluating = false;
  // A structured binding, which a lambda captures without the rest of the object.
  bool is_binding = false;
  // Not the first "_" of its block: such variables have no name that can be used.
  bool is_repeated = false;
  // The scope that a local variable is in, and how many nodes the body had then.
  uint32_t local_scope = 0, first_node = 0;
  // A parameter: its default argument begins at this token. A static member of a template: its initializer.
  uint32_t default_token = 0;
  // A static member: the initializer in the class, "=" or "{", if it was not read yet; and where names are looked up.
  uint32_t init_token = 0;
  // Where the definition is, if it is not in a class. Compares with order.
  uint32_t definition = 0;
  // Of a parameter: how many lists of parameters are around it.
  uint32_t list_depth = 0;
  // Its number among the static variables with the name in the function, for the symbol.
  uint32_t local_number = 0;
  // Members of unions without a name and structured bindings: what the name stands for.
  NodeId alias = NodeId::None;
  // The initializer of a variable that lives as long as the program, or None. In `body`.
  NodeId init = NodeId::None;
  // The number of a temporary among those of `extended_by`, and how many this variable has.
  uint32_t temporary_number = 0, num_temporaries = 0;
  // For lowering: the slot or address in the function.
  mutable uint32_t slot = ~0u;
  DeclScope *init_scope = nullptr;
  const Body *body = nullptr;
  // The end of the elements that the initializer gives to a flexible array, or 0.
  uint64_t flexible_end = 0;
  // A temporary: the static variable that it lives as long as.
  Variable *extended_by = nullptr;
  // A thread_local variable of C++: returns its address when it is initialized.
  struct Function *thread_wrapper = nullptr;
  // The function that a static local variable is in.
  const Function *function = nullptr;
};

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
  bool is_static_storage = false;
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
  // Only what the attribute enable_if says about the arguments.
  bool is_condition = false;
  // What the constraint says, once that is known.
  bool is_constraint_known = false, is_constraint_satisfied = false;
  // The number of the builtin function with the same name; 0 if there is none.
  uint16_t builtin = 0;
  // For `deallocate`: DeleteFlags.
  uint16_t deallocate_flags = 0;
  std::span<Variable *> params;
  // Parameters that are packs, with their elements among params.
  std::span<PackDecl *const> packs;
  Body *body = nullptr;
  // The class that it is a member of.
  Record *parent = nullptr;
  // Its body in the array of tokens, if that was not parsed yet: the opening brace, or 0.
  uint32_t body_token = 0;
  // The parentheses after noexcept or the = of a default, to be read when it is needed.
  uint32_t noexcept_token = 0;
  // The constraint after the parameters, or 0.
  uint32_t requires_token = 0;
  // The parameter that every call must have; more have default arguments.
  uint32_t num_required = 0;
  // Bytes from the address point of the virtual table of its class.
  int32_t vtable_index = -1;
  // The enclosing function of a lambda or local class is reached over the parent.
  uint32_t num_lambdas = 0;
  // The place of its name in the declaration, for the instantiation of its definition.
  uint32_t declarator_token = 0;
  SourceLoc first_loc = 0, body_loc = 0, end_loc = 0;
  // For names: what it demands from template arguments. For an instance, that of its template has it.
  const struct EncodedConstraints *constraints = nullptr;
  // The object that it is called on.
  Variable *this_param = nullptr;
  // Where the names in its body are looked up.
  DeclScope *body_scope = nullptr;
  // Lambdas: the operator has the conversion to a pointer, that has what the pointer leads to, and that the operator.
  Function *lambda_link = nullptr;
  // The constructor of a base that it stands for.
  Function *inherited = nullptr;
  // A virtual destructor: what frees the object after it.
  Function *deallocate = nullptr;

  bool hasExplicitObject() const { return is_static_member && !params.empty() && params[0]->is_object; }
};

// A parameter of a template.
struct TemplateParam {
  enum Kind : uint8_t { Type, Value, Template } kind = Type;
  bool is_pack = false;
  SourceLoc loc = 0;
  Identifier *name = nullptr;
  // Value: the first token of its declaration, or that of the constraint of a type, or "requires" of a template.
  uint32_t declaration = 0;
  // The default argument, or 0; and the parameters whose names it uses, which another declaration may have.
  uint32_t default_token = 0;
  std::span<const TemplateParam> default_names;
  // Value: its type, which may depend on other parameters.
  QualType type;
  // Template: its own parameters.
  std::span<const TemplateParam> params;
  // Of a type; the parameters of a template do not count.
  bool has_constraint = false;
  // Type: the concept in front of it.
  const Decl *concept_decl = nullptr;
  // Of a pack that goes through a pack of a template around it: one for each argument, no more and no less.
  bool is_fixed = false;
  std::span<const TemplateParam> elements = {};
  // "auto" as the type of a parameter of a function.
  bool is_invented = false;
};
using TemplateParams = std::span<const TemplateParam>;

// The definition of a member of a class template outside of it. Which member it is, a class shows that needs it.
struct MemberDefinition {
  MemberDefinition *next = nullptr;
  // Of the class templates around it, and of the member if it is a template.
  std::span<const TemplateParams> lists;
  // The classes between the template and the member, and the member.
  std::span<Identifier *const> path;
  bool is_class = false;
  // Where the declaration begins, "requires" of the last list or 0, and a class: what follows the name.
  uint32_t first_token = 0, requires_token = 0, body_token = 0;
  // The "<" of a partial specialization of a member template, or 0.
  uint32_t pattern_token = 0;
  DeclScope *outer = nullptr;
};

struct Template : Decl {
  enum Kind : uint8_t { Class, Function, Alias, Variable, Concept, Param } template_kind = Class;
  TemplateParams params;
  // The scope that its declaration is read in.
  DeclScope *outer = nullptr;
  // The first token after the parameters; "requires" if they have a clause.
  uint32_t first_token = 0, requires_token = 0;
  // Alias: first_token is that of its attributes instead of its type.
  bool has_type_attributes = false;
  // Class: the token after the name, if this is the definition. Function: that of the body.
  uint32_t body_token = 0;
  bool is_defined = false, is_union = false;
  // Function: another declaration, with the body.
  Template *definition = nullptr;
  // Class: deduction guides, linked by next.
  Template *guides = nullptr;
  // Function: with types that depend on the parameters. Class: the type inside of itself.
  hir::Function *function = nullptr;
  // Partial specializations of the primary template, linked; and the arguments that they are for.
  Template *next_partial = nullptr;
  Template *primary = nullptr;
  std::span<const TemplateArg> pattern;
  // The "<" of these arguments. They have to be read again if deduction does not show whether they fit.
  uint32_t pattern_token = 0;
  bool is_simple = false;
  // Definitions of members outside of the class, linked.
  MemberDefinition *definitions = nullptr;
  // Alias: a template argument whose parameter has default arguments of its own.
  Template *target = nullptr;
  // Param: its number as in TemplateParam types.
  uint64_t index = 0;
  // Param: T::template U, as the name of a type.
  QualType dependent;
  uint8_t visibility = 0, own_visibility = 0;
  // The partial specializations outside of the class have been looked for.
  bool has_outer_partials = false;
  // "template <> template <class U> struct A<int>::B": it replaces that of the class template around it.
  bool is_member_specialization = false;
  // One of the parameters has a constraint.
  bool has_constraint = false;
  // Function: a deduction guide, or a constructor in the role of one.
  bool is_guide = false, is_implicit_guide = false, is_aggregate_guide = false;
  // Function: the operator of a generic lambda, which has no name in front of its parameters.
  bool is_lambda = false;
  // Class: the constructors are among the guides.
  bool has_constructor_guides = false;
  enum Builtin : uint8_t { None, MakeIntegerSequence, TypePackElement } builtin = None;
  std::span<const std::string_view> abi_tags;
  // The constructor template of a base that it stands for.
  Template *inherited = nullptr;
};
// What a using-declaration names.
inline Decl *targetOf(Decl *d) {
  while (d && d->kind == DeclKind::Using)
    d = static_cast<UsingDecl *>(d)->target;
  return d;
}

// Functions, and templates of them.
inline bool isFunctionLike(const Decl *d) {
  d = targetOf(const_cast<Decl *>(d));
  return d &&
         (d->kind == DeclKind::Function ||
          (d->kind == DeclKind::Template && static_cast<const Template *>(d)->template_kind == Template::Function));
}

// Names a type that is no template.
inline bool isTypeLikeDecl(const Decl *d) {
  d = targetOf(const_cast<Decl *>(d));
  return d && (d->kind == DeclKind::Record || d->kind == DeclKind::Enum || d->kind == DeclKind::Typedef);
}
} // namespace lamvil::hir
