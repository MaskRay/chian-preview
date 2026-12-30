//===- Parser.h - From tokens to typed HIR ----------------------*- C++ -*-===//
#pragma once

#include "Front/Conversions.h"
#include "Front/Outline.h"
#include "HIR/Attributes.h"
#include "HIR/Builtins.h"
#include "HIR/Client.h"
#include "HIR/Interpreter.h"
#include "HIR/Layout.h"
#include "HIR/VTable.h"
#include "Lex/Diagnostics.h"
#include "Lex/Lexer.h"
#include "Lex/Literal.h"
#include "Support/Containers.h"
#include "Support/DenseMap.h"
#include <array>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace lamvil::hir {
struct DeclSpec {
  SourceLoc loc = 0;
  QualType type;
  Storage storage = Storage::None;
  // The keyword is thread_local, _Thread_local or __thread.
  std::string_view thread_keyword;
  bool is_thread = false, may_run_code = false, is_inline = false, is_auto_type = false, is_constexpr = false;
  // The type has no specifier: int.
  bool is_implicit_int = false;
  bool is_virtual = false, is_explicit = false, is_friend = false, is_mutable = false, is_consteval = false,
       is_constinit = false;
  // explicit(x): the token after the parenthesis.
  uint32_t explicit_token = 0;
  // The class or enumeration that the specifiers declare or define.
  bool declares_type = false, defines_type = false;
  // What auto is in the first declarator with an initializer.
  QualType deduced;
  const Identifier *deduced_name = nullptr;
  // Behind "new", where "struct S;" is no declaration.
  // Nothing is declared: "struct S" before a semicolon only names it.
  bool is_type_only = false;
  // Where no class or enumeration may be defined, or null. Empty: a brace there is no definition.
  const char *place = nullptr;
  Attributes attrs;
};

// A name of C++ with the scope in front of it.
struct QualifiedName {
  SourceLoc loc = 0;
  bool is_qualified = false, is_global = false;
  // It is the name of a declaration, so that only one with arguments has to be there.
  bool is_declared = false;
  // The last name was read with its arguments.
  bool is_parsed = false;
  // Null after a type that depends on parameters.
  DeclScope *scope = nullptr;
  QualType scope_type;
  Identifier *name = nullptr;
  Decl *decl = nullptr;
  Template *tmpl = nullptr;
  bool has_args = false;
  std::vector<TemplateArg> args;
  // The "<" of these.
  uint32_t args_token = 0;
  // What a conversion function converts to, or a destructor destroys.
  QualType type;
  FunctionKind function_kind = FunctionKind::Plain;
  Tok op = Tok::Eof;
  bool is_array_operator = false;
  Identifier *destroyed_name = nullptr;
};

struct Declarator {
  Identifier *name = nullptr;
  SourceLoc loc = 0;
  QualType type;
  Attributes attrs;
  // C: of the pointer that an array parameter becomes, from the brackets.
  unsigned array_quals = 0;
  // Of the function that is declared.
  std::vector<Variable *> params;
  std::vector<PackDecl *> packs;
  bool has_params = false;
  // The parameters are only names, whose types follow.
  std::vector<Identifier *> old_style_names;
  // C: tags (true) and constants that the parameters declare, for the body.
  std::vector<std::pair<Decl *, bool>> declared_in_params;
  // C++: the whole name.
  std::unique_ptr<QualifiedName> id;
  bool is_pack = false;
  uint32_t noexcept_token = 0, requires_token = 0;
  // It says noexcept(false), or throw(X).
  bool may_throw = false;
  bool is_static_member = false;
  // The token where the name is.
  uint32_t token = 0;
  // No specifier said the type: only constructors and the like can be declared.
  bool has_no_type = false;
};

// The member of a class template that a declaration outside of it names.
struct MemberName {
  // The class, as it depends on parameters; null: no such declaration.
  QualType scope;
  Identifier *name = nullptr;
  // The token behind the name.
  const Token *after = nullptr;
};

// What the parser is doing. Another one takes its place while it reads a body or an instantiation somewhere else.
struct ParseContext {
  struct SwitchInfo {
    // Of the values, and of the condition before it is promoted, null in C.
    QualType type, condition_type;
    NodeId last_case;
    NodeId first_case;
    bool has_default;
    uint32_t region;
    // Of the statement.
    const Token *end = nullptr;
  };
  // A lambda whose body is read.
  struct Lambda {
    Record *record;
    const ParseContext *outer;
    bool captures_by_copy = false, captures_by_reference = false;
    std::vector<Capture> captures;
    // The values of the captures, in the body around it.
    std::vector<NodeId> inits;
    // Those that captures with an initializer declare.
    std::vector<Variable *> own_variables;
    // Of those, the packs.
    std::vector<PackDecl *> own_packs;
    // The bracket before the captures.
    const Token *open = nullptr;
  };

  const Token *t = nullptr;
  // The lists of parameters that the parser is in.
  uint32_t num_param_lists = 0;
  std::unique_ptr<Body> function_body;
  // The body that nodes are appended to: function_body or that of the unit.
  Body *body = nullptr;
  Function *function = nullptr;
  // The scope of statements, see Body::scopes.
  uint32_t scope = 0;
  std::vector<SwitchInfo> switches;
  unsigned num_loops = 0;
  // Labels of the function that are used or defined, and those of __label__ in the blocks around, which hide them.
  std::vector<std::pair<Identifier *, Label *>> labels, local_labels;
  // What a jump may not enter: the scope of a variable behind its initialization, a try block. The outer one of each;
  // 0 is the whole function, and the list is empty if there is no other one.
  std::vector<uint32_t> regions;
  uint32_t region = 0;
  struct Jump {
    const Label *label;
    uint32_t region;
    SourceLoc loc;
  };
  std::vector<Jump> jumps;
  // The depth of a block whose names may not be those of the condition or parameter before it.
  uint16_t controlled_depth = 0;
  // Assignments to the sizes of variable arrays that the next declaration or expression needs.
  std::vector<NodeId> pending_sizes;
  // See Variable::flexible_end.
  uint64_t flexible_end = 0;
  // Set by statements for HasLabel.
  uint32_t num_labels = 0;
  bool is_in_prototype = false;
  // Of the function whose parameters are read: it is declared by a name without "::".
  bool is_free_function = false;

  // C++
  // The innermost namespace, class or list of template parameters.
  DeclScope *names = nullptr;
  // The number of scopes of statements when names was entered: declarations go there until another one begins.
  uint16_t names_depth = 0;
  // Locals up to this depth belong to another function.
  uint16_t hidden_depth = 0;
  Access access = Access::Public;
  // Using-directives in blocks, with the depth.
  std::vector<std::pair<DeclScope *, uint16_t>> block_directives;
  // The operand of sizeof, decltype and the like.
  bool is_unevaluated = false;
  // The class that a constructor copies an object of. If its argument needs such a copy first, there is no end.
  const Record *copied_class = nullptr;
  // The statement of "if constexpr" that is not taken: its errors count, but nothing in it is used.
  bool is_discarded = false;
  // The first statement of "if consteval": calls of consteval functions are part of a larger evaluation.
  bool is_immediate = false;
  // The arguments of a template fit only if the types that it names are accessible.
  bool checks_types = false;
  // Types with restricted access in a declaration that does not say yet whose it is; null: the context is known.
  struct NamedType {
    const Decl *decl;
    SourceLoc loc;
    const Record *naming;
  };
  std::vector<NamedType> *named_types = nullptr;
  // In a cast of C.
  bool ignores_base_access = false;
  // In a member of a class template that has no instance: who its friends are is not known.
  bool ignores_access = false;
  // C23: the initializer of a constexpr variable is read, whose values have to fit exactly.
  bool is_exact = false;
  // C: the declarator is that of a field or of a static variable, whose bounds have to be constant.
  bool folds_bounds = false;
  // The template of whose declaration an instance is made.
  const Template *substituted = nullptr;
  // A default argument is read: the call that it is for.
  SourceLoc default_loc = 0;
  // The parameters that it can only name in unevaluated operands.
  const std::vector<Decl *> *unusable = nullptr;
  // ">" ends the arguments of a template.
  bool is_greater_end = false;
  // In the arguments of a template.
  bool is_template_arg = false;
  // The first half of the >> at t is read.
  bool is_half_read = false;
  // Errors only set the flag, see Trial.
  unsigned trial_depth = 0;
  // The operand of &, which names a member instead of using it.
  bool is_address_operand = false;
  // A user-defined conversion is in progress: the arguments of the constructor take no other one.
  bool is_nested_conversion = false;
  // Temporaries in the expression that have to be destroyed.
  unsigned num_temporaries = 0;
  Lambda *lambda = nullptr;
  // In the trailing return type of one that cannot change what it captures by copy.
  const Lambda *const_lambda = nullptr;
  // References in the expression to constants of an enclosing function whose value was not read yet.
  std::vector<NodeId> named_constants;
  // A return statement, its scope, and the variable that it gives or null: for the place of the result.
  struct Returned {
    NodeId statement;
    uint32_t scope;
    const Variable *variable;
  };
  std::vector<Returned> returned;
  // The first scope in the innermost try block around: a throw moves only variables of it.
  uint32_t try_scope = 0;
  // In the block of a function-try-block, whose handlers see the parameters.
  bool is_function_tried = false;
  // The object whose members get their default initializers: Opaque, or None.
  NodeId initialized_object = NodeId::None;
  bool uses_initialized_object = false;
  const Record *initialized_record = nullptr;
  // The base whose value is read; it may be abstract.
  const Record *initialized_base = nullptr;
  // The variable whose initializer is read.
  const Decl *initialized_variable = nullptr;
  // The type of "this" in a declaration.
  QualType this_type;
  // In the exception specification or the result of a static member function, which has none.
  bool has_no_this = false;
  // In the operand of typeid: where a member is named without an object, valid if it is not evaluated.
  SourceLoc *member_without_object = nullptr;
  // An implicit assignment copies a base: only its own part, and no virtual call.
  bool is_base_assignment = false;
  // The type of the result with "auto" in it, for later return statements.
  QualType result_pattern;
  // The value of a statement expression is needed.
  bool wants_value = false;
  // The element of packs that names stand for, or -1.
  int32_t pack_index = -1;
  // The declaration of a template is read: names of parameters stand for types and values that depend on them.
  bool is_signature = false;
  // Where a declaration of a member of a class template says which one it is, before it fails.
  MemberName *member_name = nullptr;
  // "auto" in parameters: where new parameters of the template go, or which arguments they have and the next one.
  std::vector<TemplateParam> *invented = nullptr;
  std::span<const TemplateArg> auto_args;
  uint32_t num_autos = 0;
  // Declarations of a class are read, which do not see what comes after them in it.
  bool is_in_order = false;
};

class Parser : ParseContext, InterpreterHost {
  struct Binding {
    Identifier *name;
    Decl *previous;
    uint16_t previous_depth;
    bool is_tag;
  };
  // Leaves the scope of declarations at its end.
  class ScopeGuard {
    Parser &p;
    const uint32_t region;

  public:
    explicit ScopeGuard(Parser &p) : p(p), region(p.region) { p.enterScope(); }
    ~ScopeGuard() { p.leaveScope(), p.region = region; }
  };
  // Declarations go to another namespace, class or list of parameters until its end.
  class NamesGuard {
    Parser &p;
    DeclScope *outer;
    uint16_t outer_depth;
    Access outer_access;

  public:
    NamesGuard(Parser &p, DeclScope *scope)
        : p(p), outer(std::exchange(p.names, scope)), outer_depth(std::exchange(p.names_depth, p.depth())),
          outer_access(p.access) {}
    // Only restores them.
    explicit NamesGuard(Parser &p) : p(p), outer(p.names), outer_depth(p.names_depth), outer_access(p.access) {}
    NamesGuard(const NamesGuard &) = delete;
    DeclScope *outerNames() const { return outer; }
    ~NamesGuard() { p.names = outer, p.names_depth = outer_depth, p.access = outer_access; }
  };
  // The access of types in a declaration is checked when it is known what it declares, at the latest at its end.
  // `is_known`: at once.
  class AccessGuard {
    Parser &p;
    std::vector<NamedType> types, *const outer;

  public:
    explicit AccessGuard(Parser &p, bool is_known = false)
        : p(p), outer(std::exchange(p.named_types, is_known ? nullptr : &types)) {}
    AccessGuard(const AccessGuard &) = delete;
    ~AccessGuard() {
      p.checkNamedTypes(nullptr);
      p.named_types = outer;
    }
  };
  // Reads something elsewhere until its end.
  class ContextGuard {
    Parser &p;
    ParseContext outer;

  public:
    // `is_nested`: the locals around it are visible.
    ContextGuard(Parser &p, const Token *at, DeclScope *names, bool is_nested = false);
    ~ContextGuard();
    ParseContext &context() { return outer; }
  };
  // An error until its end only means that something does not fit.
  class Trial {
    Parser &p;
    const Token *start;
    bool half, outer_unevaluated;
    unsigned outer_temporaries;
    uint32_t num_nodes, num_lists, num_initializers;
    DeclScope *names;
    unsigned names_depth;
    Access access;
    void undo();

  public:
    explicit Trial(Parser &p);
    Trial(const Trial &) = delete;
    ~Trial();
    // Ends it: the parser stays where it is if nothing failed.
    bool succeed();
    bool is_over = false;
  };

  // From the beginning of a declaration or statement on: after an error in it the parser can go on behind it.
  class Recovery {
    Parser &p;
    const Token *start;
    DeclScope *names;
    Body *body;
    Function *function;
    uint32_t scope, try_scope;
    unsigned num_loops;
    size_t num_switches;
    uint16_t names_depth;
    Access access;
    bool is_unevaluated, is_signature, is_in_order, is_extern_c;

  public:
    explicit Recovery(Parser &p)
        : p(p), start(p.t), names(p.names), body(p.body), function(p.function), scope(p.scope), try_scope(p.try_scope),
          num_loops(p.num_loops), num_switches(p.switches.size()), names_depth(p.names_depth), access(p.access),
          is_unevaluated(p.is_unevaluated), is_signature(p.is_signature), is_in_order(p.is_in_order),
          is_extern_c(p.is_extern_c) {}
    // Returns whether the parser is behind it, or `stays` at its beginning, and may go on.
    bool recover(bool stays = false);
  };

  // Between brackets, ">" is an operator also in the arguments of a template.
  class BracketGuard {
    Parser &p;
    const bool outer;

  public:
    explicit BracketGuard(Parser &p) : p(p), outer(std::exchange(p.is_greater_end, false)) {}
    BracketGuard(const BracketGuard &) = delete;
    ~BracketGuard() { p.is_greater_end = outer; }
  };

  // The operand of sizeof and the like is not evaluated.
  class UnevaluatedGuard {
    Parser &p;
    bool outer;
    unsigned outer_temporaries;
    const Body *const body;
    const uint32_t first_node;

  public:
    explicit UnevaluatedGuard(Parser &p)
        : p(p), outer(std::exchange(p.is_unevaluated, true)), outer_temporaries(p.num_temporaries), body(p.body),
          first_node(p.body ? p.body->nodes.size() : 0) {}
    UnevaluatedGuard(const UnevaluatedGuard &) = delete;
    ~UnevaluatedGuard() {
      p.is_unevaluated = outer, p.num_temporaries = outer_temporaries;
      if (p.body && p.body == body)
        p.markUnevaluated(first_node);
    }
  };
  // Names of packs stand for one element until its end.
  class PackIndexGuard {
    Parser &p;
    int32_t outer;

  public:
    PackIndexGuard(Parser &p, int32_t index) : p(p), outer(p.pack_index) { p.setPackIndex(index); }
    PackIndexGuard(const PackIndexGuard &) = delete;
    ~PackIndexGuard() { p.setPackIndex(outer); }
  };
  // What is read is in an instance of this depth.
  class DepthGuard {
    Parser &p;
    const unsigned previous;

  public:
    DepthGuard(Parser &p, uint32_t depth);
    DepthGuard(const DepthGuard &) = delete;
    ~DepthGuard() { p.instantiation_depth = previous; }
  };
  // Reads a declaration or definition of a template with arguments until its end.
  class InstantiationGuard {
    Parser &p;
    const bool outer_c, outer_specialization, outer_single;
    const uint32_t outer_pack;
    const bool outer_probing, outer_namespace_wanted, outer_scope_wanted;
    ContextGuard guard;
    DepthGuard depth_guard;

  public:
    // `is_immediate`: errors in it mean that the arguments do not fit, if there is a Trial.
    InstantiationGuard(Parser &p, uint32_t token, DeclScope *names, bool is_immediate);
    ~InstantiationGuard();
    ParseContext &context() { return guard.context(); }
  };
  struct ClassState;
  struct UnfinishedClass;
  struct MemberInits;
  // The entries for an aggregate and what they are for.
  struct AggregateState {
    QualType type;
    std::vector<Init> entries = {};
    uint64_t num_elements = 0;
    // Opaque for its address, if a default initializer uses it.
    NodeId object = NodeId::None;
    bool uses_object = false, checks_narrowing = true;
  };

  const ParserOptions &options;
  Interpreter interpreter{*this};
  friend class PrettyPrinter;
  friend class Encoder;
  friend class TemplateBodyChecker;
  friend class UnexpandedPacks;
  Diagnostics &diags;
  Arena &arena;
  IdentifierTable &identifiers;
  Client &client;
  const OwnedVec<Token> &tokens;
  TypeTable types;
  TranslationUnit &unit;

  OwnedVec<Binding> bindings;
  OwnedVec<uint32_t> scope_starts;
  // Friends of local classes that their block has not declared yet, with its depth.
  std::vector<std::pair<Record *, uint16_t>> local_friends;
  // Arrays with another bound in a block, and what they are outside.
  struct BlockBound {
    Variable *variable;
    QualType outside;
    uint16_t depth;
  };
  std::vector<BlockBound> block_bounds;
  // After the block: only later declarations have to agree with it.
  std::unordered_map<const Variable *, QualType> outside_bounds;
  // Which constructor each delegating one calls.
  std::unordered_map<const Function *, const Function *> delegates;
  // What default arguments name of the parameters before them and of the blocks around.
  std::unordered_map<const Variable *, std::vector<Decl *>> default_names;
  // What the definition of a class in a block names of the blocks around it. Initializers of fields, default arguments
  // and conditions of noexcept can be read when these are over, or in a block that hides the names.
  std::unordered_map<const Record *, std::vector<Decl *>> block_names;
  // Externals that were declared in a block, which later declarations of the file must match.
  DenseMap<Identifier *, Entity *> block_externals;
  std::vector<Function *> deferred;
  // Where an instance has already found one that is not expanded.
  std::unordered_set<uint32_t> unexpanded_packs;
  // Of functions that are no templates; most are parsed when something uses them.
  std::vector<Function *> unread_bodies;
  // Templates of the file itself whose bodies are checked without an instance.
  // The second one is what friend declarations name.
  std::vector<std::pair<const Template *, const Template *>> unread_templates;
  // The second one: whether to check the condition after noexcept, which is not in a template.
  std::vector<std::pair<const Function *, bool>> functions_with_defaults;
  std::vector<const Field *> fields_with_values;
  std::vector<Variable *> static_members_with_values;
  // Virtual functions with those of bases that they override.
  std::vector<std::pair<const Function *, const Function *>> overriders;
  // Functions with a friend declaration that has a condition behind noexcept.
  std::vector<std::pair<const Function *, Function>> friend_conditions;
  // Whose initializers are read.
  std::vector<const Field *> fields_in_progress;
  std::unordered_set<const Decl *> noted_uses;
  // #pragma weak; a declaration may follow.
  std::vector<Identifier *> weak_names;
  std::vector<std::pair<std::string_view, uint32_t>> pack_stack;
  uint32_t pack = 0;
  uint32_t visibility = 0;
  std::vector<uint32_t> visibility_stack;
  QualType va_list_type;
  // Its address as a value, or an error without a message if `list` is none.
  NodeId vaListAddress(NodeId list, SourceLoc loc);

  // C++
  const bool is_cxx;
  // Signed arithmetic that overflows is no constant expression.
  const bool checks_overflow;
  DeclScope global_names;
  // Declarations have the language linkage "C".
  bool is_extern_c = false;
  // Directly behind template <>, or extern "C" without braces.
  bool is_specialization = false, is_single_linkage = false;
  bool is_in_function_try = false;
  uint32_t num_init_functions = 0;
  uint32_t num_thread_initializers = 0;
  // Declared so far: without any there are no expansions.
  uint32_t num_packs = 0;
  // The error is one also in a Trial.
  bool is_fatal = false;
  // Lookup for a guess, which does not fail.
  bool is_probing_names = false;
  // After "using namespace" other things do not hide a namespace.
  bool is_namespace_wanted = false;
  // The lookup skips what is no type and no namespace.
  bool is_scope_wanted = false;
  // The classes that declare a function as a friend.
  std::unordered_multimap<const Decl *, const Record *> friend_owners;
  // Classes whose name was declared again by a typedef in the same class.
  std::unordered_set<const Record *> classes_with_typedef;
  // Functions with the attribute enable_if, and those that evaluate its condition.
  std::unordered_map<const Function *, Function *> enable_conditions;
  // The objects that are arguments of templates, by type and symbol.
  std::map<std::pair<const Type *, std::string>, Variable *> argument_objects;
  // The type that was found at a token, as declarations and expressions both look for it.
  struct {
    const Token *first, *end;
    QualType type;
    const DeclScope *names;
    uint32_t num_bindings;
    bool is_typename, is_half_read;
  } known_name{};
  // Of a name in a function: how many static variables, classes and lambdas have it.
  std::map<std::pair<const Decl *, const Identifier *>, uint32_t> local_numbers;
  uint32_t num_unnamed = 0;
  // How many times ensureInitializer has read one; its nodes stay.
  uint32_t num_initializers = 0;
  Function *operator_new[2] = {}, *operator_delete[2] = {};
  // A template with arguments: its Record, Function or Variable, the bits of a type, or whether a concept holds.
  struct InstanceKey {
    const Template *tmpl;
    std::span<const TemplateArg> args;
    bool operator==(const InstanceKey &o) const {
      return tmpl == o.tmpl && std::equal(args.begin(), args.end(), o.args.begin(), o.args.end());
    }
  };
  struct InstanceHash {
    size_t operator()(const InstanceKey &k) const {
      return hashOf(k.args) ^ reinterpret_cast<uintptr_t>(k.tmpl) * 0x9e3779b97f4a7c15;
    }
  };
  std::unordered_map<InstanceKey, uintptr_t, InstanceHash> instances;
  // By the token of the brace.
  std::unordered_map<uint32_t, Outline> outlines;
  std::vector<const DeclScope *> outlined_scopes;
  // Those of namespaces, which wait.
  std::deque<Outline> namespace_outlines;
  // While a waiting declaration is read: those from its token on do not exist yet.
  uint32_t read_limit = ~0u;
  std::unordered_map<const Record *, std::shared_ptr<UnfinishedClass>> unfinished_classes;
  // They got instances then; "extern template" may follow.
  std::vector<const Template *> limited_templates;
  // A class of a header is declared when something names it, and defined when something needs its members.
  struct WaitingClass {
    const DeclScope *scope;
    uint32_t number, key, body;
  };
  DenseMap<const Record *, WaitingClass> waiting_classes;
  // While a declaration that waited is read: "class" or the like of the definition that goes on waiting, and its entry.
  WaitingClass waiting_class = {};
  // Of these classes: a lookup in them needs the definition.
  Outline no_outline;
  PendingMembers undefined_members{&no_outline, 0, {}};
  // The templates that parameters of templates stand for, by level and number.
  std::map<uint64_t, Template *> param_templates;
  unsigned instantiation_depth = 0;
  // Without nodes, for the next contexts: they keep their memory.
  std::vector<std::unique_ptr<Body>> spare_bodies;

  // Parser.cpp: tokens, scopes, pragmas
  bool failed() const { return diags.has_failed; }
  void fail(SourceLoc loc, std::string message);
  bool complain(SourceLoc loc, std::string message);
  bool goOnAt(const Token *here);
  bool failTo(SourceLoc loc, std::string message) { return fail(loc, std::move(message)), false; }
  void traceTrial(SourceLoc loc, const std::string &message);
  void unsupported(SourceLoc loc, std::string feature);
  std::string print(QualType t) const { return hir::print(t, is_cxx); }
  static std::string print(std::span<const TemplateArg> args) { return hir::print(args); }
  static std::string print(const DeclScope &s) { return hir::print(s); }
  const Token *afterError(const Token *start);
  void next() { ++t; }
  bool at(Tok k) const { return t->kind == k; }
  const Token &peek(unsigned n = 1) const;
  bool accept(Tok k) {
    if (t->kind != k)
      return false;
    ++t;
    return true;
  }
  void expect(Tok k);
  // The token after the one that closes the bracket at `open`.
  // Of something else, as after an error: the place itself.
  const Token *afterBracket(const Token *open) const {
    return open->is(Tok::LParen) || open->is(Tok::LBrace) || open->is(Tok::LBracket) ? &tokens[open->match] + 1 : open;
  }
  void enterScope() { scope_starts.push(bindings.size()); }
  void leaveScope();
  // After a declaration of a variable that had this type (null: none) before.
  void noteBlockBound(Variable &v, QualType before);
  uint16_t depth() const { return scope_starts.size(); }
  void bind(Decl *d, bool is_tag = false);
  Decl *lookupInScope(const Identifier *id, bool is_tag = false) const;
  // The declaration at file scope although another one hides it.
  Decl *lookupInFile(const Identifier *id) const;
  void parsePragma();
  bool isTypeName(const Token &t);
  // A token that a declaration may begin with.
  bool isDeclarationStart(const Token &t);
  // Begins a type name after specifiers that say nothing about the type.
  bool isTypeStart(const Token &t);
  void addPredefined();
  template <class T> T *create(DeclKind kind, SourceLoc loc, Identifier *name, QualType type) {
    T *d = arena.create<T>();
    d->kind = kind, d->loc = loc, d->name = name, d->type = type;
    return d;
  }

  // Names.cpp
  // Later tokens have larger ones; see Decl::order.
  uint32_t position() const { return uint32_t(t - tokens.begin()) + 1; }
  uint32_t indexOf(const Token *token) const { return uint32_t(token - tokens.begin()); }
  // Declarations are those of a function.
  bool isBlockScope() const { return depth() > names_depth; }
  void declare(Decl *d, DeclScope &scope);
  // In the innermost scope of any kind.
  void declareHere(Decl *d);
  // The declarations of the name in the scope; reads those that wait for it.
  Decl *find(const DeclScope &scope, const Identifier *id) {
    if (scope.pending && (scope.kind != DeclScope::Namespace || id->num_waiting))
      readPending(scope, id);
    return scope.findKnown(id);
  }
  // The ones that the declarator can declare again. Those of an operator that a friend finds are many; if one of them
  // is read after the friend, that is the same function.
  Decl *findPrevious(const DeclScope &scope, const Declarator &d, bool is_friend) {
    return is_friend && d.name->name.starts_with("operator") ? scope.findKnown(d.name) : find(scope, d.name);
  }
  Decl *findIn(const DeclScope &scope, const Identifier *id);
  // `id`: the name of all.
  Decl *joinResults(std::span<Decl *const> found, const Identifier *id);
  void findInNamespace(DeclScope &scope, const Identifier *id, SmallVectorImpl<Decl *> &found,
                       SmallVectorImpl<const DeclScope *> &visited, bool with_directives);
  Decl *lookupInScopeOf(DeclScope &scope, const Identifier *id);
  template <class Fn> bool visitMembers(Record &r, const Identifier *id, bool is_plain_name, uint32_t limit, Fn &fn);
  Decl *lookupMember(Record &r, const Identifier *id, bool is_plain_name = false, uint32_t limit = ~0u);
  Decl *mergeMembers(Record &r, const Identifier *id, bool is_plain_name, uint32_t limit);
  Decl *findScopeInBases(const Record &r, const Identifier *id);
  bool isDependentBase(const Token *p, const Token *end);
  Decl *findUnqualified(const Identifier *id);
  Decl *lookupUnqualified(const Identifier *id) {
    Decl *d = findUnqualified(id);
    return d && d->kind == DeclKind::Pack ? elementOfPack(d) : d;
  }
  Decl *lookup(const Identifier *id);
  Decl *typeAmong(Decl *d);
  void lookupByArguments(const Identifier *id, std::span<const NodeId> args, std::vector<Decl *> &found);
  template <class Fn> bool anyFriendOwner(const Decl *d, Fn fn) const {
    const auto [first, last] = friend_owners.equal_range(d);
    return std::any_of(first, last, [&](const auto &p) { return fn(*p.second); });
  }
  bool isInside(const Record &r) const;
  DeclScope *scopeOfType(QualType type);
  Template *templateAmong(Decl *d, uint32_t limit = ~0u);
  const Template *templateForArgs(Decl *d, const Template *tmpl) const;
  QualType typeOfDecl(Decl *d);
  Decl *lookupName(QualifiedName &q);
  // Reads what is before the last name, or a name with template arguments. False after an error.
  bool parseScope(QualifiedName &q);
  Decl *lookupScopeName(const Identifier *id);
  Decl *lookupTag(const Identifier *id);
  bool enterType(QualifiedName &q, QualType type);
  Identifier *specialName(std::string_view name);
  bool parseOperatorName(QualifiedName &q);
  bool parseName(QualifiedName &q);
  QualType parseTypeOfName(bool is_typename);
  bool isTypeNameAt(const Token *p);

  // Attributes.cpp
  // Reads all __attribute__ and [[ ]] that follow.
  void parseAttributes(Attributes &a, uint32_t place = 0);
  void parseGNUAttribute(Attributes &a, uint32_t place = 0);
  void parseBracketAttributes(Attributes &a, uint32_t place = 0);
  // `place`: one of AttributePlaces, or 0 if the declaration is not known yet: checkPlace is called with it.
  void parseAttribute(const Token *scope, const Token &word, Attributes &a, uint32_t place, bool in_brackets);
  bool checkAttribute(const WrittenAttribute &w, SourceLoc loc, Attributes &a, uint32_t place);
  bool checkPlace(const Attributes &a, uint32_t place);
  bool checkAttributesOf(Entity &e, const Attributes &a);
  // Attributes::noted is the number of the last one + 1.
  struct NotedAttribute {
    uint32_t next;
    SourceLoc loc;
    const AttributeRule *rule;
    WrittenAttribute written;
  };
  std::vector<NotedAttribute> noted_attributes;
  // Of the last one that has a bit in Attributes::exclusive.
  SourceLoc exclusive_loc;
  // Of the last name for the assembler.
  SourceLoc asm_loc;
  std::string_view attributeString();
  uint64_t attributeNumber();
  // Sets the alignment to the larger one.
  void parseAlignas(Attributes &a);
  // Something has it that cannot be aligned: `why` is the rest of the message.
  bool checkAlignas(const Attributes &a, const Attributes &b, QualType type, uint32_t natural = 0);
  bool rejectAlignas(const Attributes &a, const char *why);
  bool atAttribute() const { return at(Tok::Attribute) || (at(Tok::LBracket) && peek().is(Tok::LBracket)); }
  // What attributes make of the type itself: mode and vector_size.
  QualType applyTypeAttributes(QualType type, Attributes &a, SourceLoc loc);

  // Declarations.cpp
  bool checkRestrict(QualType type, SourceLoc loc);
  void parseSpecifiers(DeclSpec &spec, bool is_type_only = false);
  unsigned parseQualifiers(Attributes &attrs);
  QualType parseRecord(bool is_union);
  void parseFields(Record &r, std::vector<Field *> &fields);
  QualType parseEnum();
  QualType parseTypeof();
  // Parses a declarator whose innermost type is `base`.
  void parseDeclarator(QualType base, Declarator &d, bool is_abstract_allowed = false);
  QualType parsePointers(QualType base, Declarator &d);
  QualType parseDirectDeclarator(QualType base, Declarator &d, bool is_abstract_allowed);
  QualType parseSuffixes(QualType base, Declarator &d, bool is_direct);
  QualType parseArraySuffix(QualType base, Declarator &d);
  QualType parseParameters(QualType result, Declarator &d, bool is_direct);
  void parseOldStyleParameters(Declarator &d);
  // `place`: see DeclSpec.
  QualType parseTypeName(const char *place = "a type specifier");
  QualType adjustParameter(QualType t, unsigned array_quals = 0);
  bool parseStaticAssert();
  void parseExternalDeclaration();
  // Returns the declarations of a statement as nodes in `out`.
  void parseLocalDeclaration(std::vector<NodeId> &out);
  void declareTypedef(DeclSpec &spec, Declarator &d);
  bool checkRegisterVariable(const DeclSpec &spec, const Declarator &d);
  Variable *declareVariable(DeclSpec &spec, Declarator &d);
  Function *declareFunction(DeclSpec &spec, Declarator &d);
  void mergeAttributes(Entity &e, const Attributes &a);
  void checkRedeclaration(Entity &previous, QualType type, SourceLoc loc);
  bool foldStatic(NodeId &id);
  void parseInitializedVariable(DeclSpec &spec, Declarator &d, Variable *v, std::vector<NodeId> *out);
  void readBody(Function &f, const Declarator &d);
  void parseFunctionBody(Function &f, Declarator &d);
  void parseBody(Function &f, std::vector<NodeId> &statements);
  bool isInlineOnly(const Function &f) const;
  bool callsItself(const Function &f, const Body &b) const;
  bool isEmittedAtOnce(const Function &f) const;
  void finishUnit();
  Variable *createLocal(QualType type, Identifier *name, SourceLoc loc);
  NodeId declareNode(Variable *v, NodeId init, SourceLoc loc);
  void flushSizes(std::vector<NodeId> &out);
  // The value of an integer constant expression.
  bool parseConstant(__int128 &value, const char *what);

  // Initializer.cpp
  struct InitContext;
  NodeId parseInitializer(QualType &type, SourceLoc loc);
  void parseInitList(InitContext &c, QualType type, uint64_t offset);
  void initFlexible(InitContext &c, QualType type, uint64_t offset);
  void parseInitElements(InitContext &c, QualType type, uint64_t offset, bool has_braces, NodeId first);
  void initObject(InitContext &c, QualType type, uint64_t offset, const Field *bit_field, NodeId first);
  void parseDesignated(InitContext &c, QualType type, uint64_t offset, const Field *bit_field);
  // Forgets the entries for a part of the object.
  void removeInits(InitContext &c, uint64_t offset, uint64_t size);
  bool hasMoreFields(const Record &r, size_t index, bool has_braces) const;
  NodeId convertInitializer(NodeId e, QualType type);
  bool checkConstexprType(QualType type, SourceLoc loc);
  void addInit(InitContext &c, QualType type, uint64_t offset, const Field *bit_field, NodeId value);
  NodeId parseCompoundLiteral(QualType type, SourceLoc loc);
  bool isStringFor(QualType type) const;
  NodeId stringInitializer(QualType &type, NodeId string);

  // Statements.cpp
  NodeId parseStatement();
  // `is_controlled`: by a statement or handler with a scope for its variables.
  NodeId parseBlock(bool is_controlled = false);
  void protect();
  void checkJumps();
  NodeId parseCaseValue();
  void checkCases();
  // The items up to the closing brace, with a scope of its own unless `has_scope`.
  NodeId parseBlockItems(SourceLoc loc, uint32_t scope, NodeId *value);
  NodeId parseExpressionStatement(bool is_value_wanted);
  NodeId parseIf();
  NodeId parseSwitch();
  NodeId parseCase();
  NodeId parseFor();
  NodeId parseLabeled(SourceLoc loc);
  const Token *afterAttributes(const Token *p);
  NodeId parseGoto();
  NodeId parseReturn();
  NodeId parseAsm();
  void parseAsmOperands(std::vector<AsmOperand> &operands, bool is_output);
  std::string_view parseStringText();
  NodeId parseCondition();
  Label *labelNamed(Identifier *name, SourceLoc loc, bool is_use = true);
  void parseLocalLabels();
  uint32_t enterStatementScope();
  NodeId statement(NodeKind kind, SourceLoc loc, NodeId a = NodeId::None, NodeId b = NodeId::None,
                   NodeId c = NodeId::None, NodeId d = NodeId::None);
  NodeId block(std::span<const NodeId> statements, uint32_t scope, SourceLoc loc);

  // Expressions.cpp: the grammar
  NodeId parseExpression();
  NodeId parseAssignment();
  NodeId parseBinary(unsigned min_precedence);
  // What may follow a binary operator's result: ? and :.
  NodeId parseConditional(NodeId e);
  NodeId parseConditionalExpression();
  BinaryOperator operatorInfo(Tok k);
  // Null if it is none.
  NodeKind assignmentOperator(Tok k);
  TypeKind characterType(Encoding e, bool is_c23) const;
  NodeId parseCast();
  NodeId parseUnary();
  NodeId parsePostfix(NodeId e);
  NodeId parsePrimary();
  NodeId parseIdentifier();
  NodeId parseNumber();
  NodeId parseCharacter();
  NodeId parseString();
  bool decodeStrings(TextLiteral &literal);
  NodeId parseSizeof(bool is_alignof);
  NodeId parseGeneric();
  NodeId parseStatementExpression();
  NodeId parseCall(NodeId callee, SourceLoc loc);
  void parseArguments(std::vector<NodeId> &args);
  NodeId parseOffsetof();
  NodeId parseVAArg();
  NodeId parseTypesCompatible();
  NodeId parseChooseExpr();
  NodeId parseConvertVector();
  NodeId parseParenthesized();
  // Adds the pending sizes in front of the value.
  NodeId withSizes(NodeId e, size_t first);

  // Semantics.cpp: nodes, conversions, operators
  NodeId add(NodeKind kind, QualType type, SourceLoc loc, NodeId a = NodeId::None, NodeId b = NodeId::None,
             NodeId c = NodeId::None, NodeId d = NodeId::None);
  Node &node(NodeId n) { return (*body)[n]; }
  QualType typeOf(NodeId n) { return (*body)[n].type; }
  SourceLoc locOf(NodeId n) { return (*body)[n].loc; }
  NodeId constant(unsigned __int128 v, QualType type, SourceLoc loc);
  NodeId floatConstant(unsigned __int128 bits, QualType type, SourceLoc loc);
  NodeId errorNode(SourceLoc loc) { return constant(0, types.intType(), loc); }
  NodeId reference(const Decl *d, SourceLoc loc);
  NodeId stringNode(std::span<const uint8_t> bytes, QualType char_type, SourceLoc loc);
  NodeId opaque(QualType type, SourceLoc loc);
  bool isIntConst(NodeId n) { return (*body)[n].is(NodeKind::IntConst); }
  bool isNullConstant(NodeId n);
  bool isZero(NodeId n);
  // The value of an expression: loads objects, turns arrays and functions into pointers.
  NodeId rvalue(NodeId e);
  NodeId promote(NodeId e);
  // The type of an integer after promotion.
  QualType promotedType(NodeId e);
  QualType usualArithmetic(NodeId &a, NodeId &b);
  NodeId cast(NodeId e, QualType type, bool is_implicit = true);
  NodeId explicitCast(NodeId e, QualType type, SourceLoc loc);
  // As by assignment. `what`: for messages.
  NodeId convert(NodeId e, QualType type, const char *what);
  NodeId condition(NodeId e);
  NodeId toVoid(NodeId e);
  NodeId binary(NodeKind op, NodeId a, NodeId b, SourceLoc loc);
  NodeId arithmetic(NodeKind op, NodeId a, NodeId b, QualType type, SourceLoc loc);
  NodeId foldInteger(NodeKind op, NodeId a, NodeId b, QualType type, SourceLoc loc);
  NodeId vectorBinary(NodeKind op, NodeId a, NodeId b, SourceLoc loc);
  bool isElementOf(NodeId scalar, QualType vector);
  bool matchVectors(NodeId &a, NodeId &b, SourceLoc loc);
  NodeId splat(NodeId scalar, QualType vector, SourceLoc loc);
  NodeId compareWithZero(NodeKind op, NodeId e, SourceLoc loc);
  NodeId vectorConditional(NodeId c, NodeId a, NodeId b, SourceLoc loc);
  NodeId elementsOf(NodeId v, std::span<const uint64_t> chosen, SourceLoc loc);
  NodeId assignComponents(NodeKind op, NodeId a, NodeId b, SourceLoc loc);
  NodeId vectorComponents(NodeId v, const Identifier *name, SourceLoc loc);
  NodeId comparison(NodeKind op, NodeId a, NodeId b, SourceLoc loc);
  bool checkPointerArithmetic(QualType pointee, SourceLoc loc);
  NodeId pointerAdd(NodeId pointer, NodeId index, bool is_negative, SourceLoc loc);
  NodeId pointerDifference(NodeId a, NodeId b, SourceLoc loc);
  NodeId logical(NodeKind op, NodeId a, NodeId b, SourceLoc loc);
  NodeId unary(Tok op, NodeId e, SourceLoc loc);
  NodeId addressOf(NodeId e, SourceLoc loc);
  NodeId dereference(NodeId e, SourceLoc loc);
  NodeId subscript(NodeId a, NodeId b, SourceLoc loc);
  NodeId member(NodeId e, Identifier *name, bool is_arrow, SourceLoc loc);
  NodeId member(NodeId base, const Field *f, SourceLoc loc);
  bool findField(const Record &r, const Identifier *name, std::vector<const Field *> &path);
  NodeId assign(NodeId a, NodeId b, SourceLoc loc);
  NodeId compoundAssign(NodeKind op, NodeId a, NodeId b, SourceLoc loc, bool is_postfix = false);
  NodeId conditional(NodeId c, NodeId a, NodeId b, SourceLoc loc);
  NodeId conditionalOrObject(NodeId a, NodeId b, SourceLoc loc);
  NodeId conditionalOrValue(NodeId a, NodeId b, SourceLoc loc);
  // Converts both to one type and returns that; null if there is none.
  QualType conditionalType(NodeId &a, NodeId &b);
  NodeId call(NodeId callee, std::vector<NodeId> &args, SourceLoc loc);
  NodeId callNode(NodeId callee, QualType result, std::span<const NodeId> args, SourceLoc loc);
  NodeId sizeOfNode(QualType type, SourceLoc loc);
  static bool isTemplateName(QualType type);
  bool tryComplete(QualType type);
  // `problem`: what the message says in front of the type.
  bool requireComplete(QualType type, SourceLoc loc, const char *problem = "incomplete type");
  void failIncomplete(QualType type, SourceLoc loc, const char *what);
  bool checkIncrement(NodeId e, Tok op, SourceLoc loc);
  bool checkAssignable(NodeId e, SourceLoc loc);
  Evaluator evaluator() { return Evaluator(*body); }
  // C: clang takes const variables in constant expressions as an extension.
  bool foldConst(NodeId n, ConstantValue &v);
  bool foldInteger(NodeId n, ConstantValue &v) {
    return foldConst(n, v) && v.kind == ConstantValue::Int && !v.isBase();
  }

  // BuiltinCalls.cpp
  Function *builtinFunction(uint16_t id, Identifier *name, SourceLoc loc);
  QualType typeOfSignature(const char *&s);
  QualType builtinType(const BuiltinInfo &info);
  // Whether a declaration with this type is of the library function.
  bool isCompatibleBuiltin(QualType type, uint16_t id);
  NodeId placeText(Builtin id, SourceLoc loc);
  NodeId sourceLocation(SourceLoc loc);
  NodeId builtinCall(uint16_t id, std::vector<NodeId> &args, SourceLoc loc);
  NodeId builtinNode(Builtin id, QualType type, std::span<const NodeId> args, SourceLoc loc);
  NodeId foldBuiltin(Builtin id, std::span<const NodeId> args, QualType type, SourceLoc loc);
  NodeId atomicBuiltin(Builtin id, std::vector<NodeId> &args, SourceLoc loc);
  NodeId overflowBuiltin(Builtin id, std::vector<NodeId> &args, SourceLoc loc);
  NodeId classifyBuiltin(Builtin id, std::vector<NodeId> &args, SourceLoc loc);
  NodeId shuffleVector(std::vector<NodeId> &args, SourceLoc loc);

  // Overload.cpp: conversions, candidates, operators
  bool isSame(QualType a, QualType b);
  bool isSameUnqualified(QualType a, QualType b);
  bool isSimilar(QualType a, QualType b);
  bool addsQualifiers(QualType from, QualType to);
  bool isBaseOf(QualType base, QualType derived);
  NodeId toBase(NodeId object, const Record &base, SourceLoc loc);
  NodeId followPath(NodeId object, std::span<const uint32_t> path, SourceLoc loc);
  NodeId toPart(NodeId object, const Record &base, bool is_virtual, SourceLoc loc);
  NodeId toDerived(NodeId object, const Record &derived, SourceLoc loc);
  template <class Fn> NodeId adjustPointer(NodeId pointer, QualType type, SourceLoc loc, Fn convert);
  NodeId pointerToBase(NodeId pointer, QualType type, SourceLoc loc);
  NodeId pointerToDerived(NodeId pointer, QualType type, SourceLoc loc);
  Function *functionOfType(NodeId e, QualType type, bool is_any_class = false);
  bool checkAddress(const Function &f, NodeId e, SourceLoc loc);
  Function *onlyFunction(NodeId e);
  StandardConversion standardConversion(NodeId e, QualType to);
  bool isReferenceRelated(QualType to, QualType from);
  bool isReferenceCompatible(QualType to, QualType from);
  void collectConversions(const Record &r, std::vector<Decl *> &found);
  Decl *findConversion(const Record &r, QualType to);
  Conversion userConversion(NodeId e, QualType to, bool with_explicit);
  Conversion objectConversion(NodeId object, const Function &f);
  bool isStringForArray(QualType type, NodeId e);
  Conversion listConversion(NodeId list, QualType to);
  Conversion conversionTo(NodeId e, QualType to);
  int compareStandard(const StandardConversion &a, const StandardConversion &b);
  int compareConversions(const Conversion &a, const Conversion &b);
  int compareCandidates(const Candidate &a, const Candidate &b);
  const Candidate *bestCandidate(const std::vector<Candidate> &candidates, bool &is_ambiguous);
  void collectOverloads(Decl *first, std::vector<Decl *> &out, uint32_t end = ~0u);
  bool isEnabled(Function &f, std::span<const NodeId> args);
  bool makeCandidate(Function &f, NodeId object, std::span<const NodeId> args, Candidate &c);
  void addCandidates(std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                     std::span<const TemplateArg> explicit_args, bool with_explicit,
                     std::vector<Candidate> &candidates);
  std::string describeArguments(std::span<const NodeId> args);
  Function *resolve(std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                    std::span<const TemplateArg> explicit_args, bool with_explicit, std::string_view name,
                    SourceLoc loc);
  void operandTypes(NodeId e, bool with_explicit_bool, std::vector<QualType> &out);
  void addBuiltinCandidates(Tok op, std::span<const NodeId> args, std::vector<Candidate> &candidates);
  bool isAssignment(Tok op);
  void evaluateFromRight(NodeId e);
  void collectOperators(Tok op, NodeId object, std::span<const NodeId> args, bool is_member_only,
                        std::vector<Decl *> &members, std::vector<Decl *> &others);
  NodeId overloadedOperator(Tok op, std::span<NodeId> args, SourceLoc loc, bool is_postfix = false);
  bool hasMatchingNotEqual(Decl *equal);

  // CXXDeclarations.cpp: namespaces, functions, variables
  void nominate(DeclScope &scope, DeclScope &other, uint32_t order = 0);
  NamespaceDecl *openNamespace(Identifier *name, bool is_inline, SourceLoc loc);
  void parseNamespace();
  void parseDeclarationsInBraces();
  void parseUsingName();
  void parseUsing();
  void parseTopLevel();
  void parseTopLevelNow();
  void readInstantiations();
  bool isParameterClause(const Token *open);
  DeclScope &enclosingNamespace();
  void declareAnonymousUnion(DeclSpec &spec, std::vector<NodeId> *out);
  Variable *createInBlock(const DeclSpec &spec, QualType type, Identifier *name, SourceLoc loc);
  void declareAnonymousMembers(const Record &r, NodeId object, DeclScope *scope);
  bool checkResult(const Declarator &d);
  void parseSimpleDeclaration(std::vector<NodeId> *out);
  void enterDeclaredScope(DeclScope &scope);
  Function *findFunction(Decl *first, QualType type, FunctionKind kind, uint32_t requires_token,
                         uint32_t enable_if_hash = 0);
  SpecialMember specialMember(const Function &f);
  void mergeParameters(Function &f, Declarator &d, bool is_definition);
  Function *createFunction(DeclSpec &spec, Declarator &d, DeclScope &scope);
  bool isInternalScope(const DeclScope *s);
  Function *declareFunctionCXX(DeclSpec &spec, Declarator &d);
  // DeclarationChecks.cpp: whether to go on
  Record *ownerOf(const DeclSpec &spec, const Declarator &d) const;
  bool checkSpecifiers(DeclSpec &spec, const Declarator &d);
  bool checkAllocation(const DeclSpec &spec, const Declarator &d, const Record *owner, bool is_template);
  bool checkOperator(const DeclSpec &spec, const Declarator &d, const Record *owner);
  bool checkLiteralOperator(const DeclSpec &spec, const Declarator &d, const TemplateParams *list);
  bool checkMain(const DeclSpec &spec, const Declarator &d, const TemplateParams *list);
  bool checkFunction(DeclSpec &spec, const Declarator &d, const TemplateParams *list);
  bool checkDefaultArguments(const Function &f);
  bool isFriendOfBlock(const Identifier *name, const Record &owner);
  bool checkFriendFunction(const Declarator &d, const Function &f, const Record &owner);
  bool checkNoDefaultArguments(std::span<Variable *const> params, const char *message = nullptr);
  bool checkDefaulted(Function &f, bool is_first);
  bool isSameCondition(uint32_t a, uint32_t b) const;
  bool checkExceptions(Function &f, const Declarator &d);
  bool checkElement(QualType element, SourceLoc loc);
  // Whether the type that is defined at `loc` may be: names without a type are described as clang does.
  bool checkMayDefine(const DeclSpec &spec, QualType type, SourceLoc loc);
  bool checkConstexpr(const Function &f, const DeclSpec &spec, const Declarator &d);
  bool checkExceptions(const Template &known, const Template &tmpl, const Declarator &d);
  void checkOverriders();
  void checkFinalOverriders(const Record &r);
  // TemplateChecks.cpp: whether to go on
  bool checkValueParam(QualType type, SourceLoc loc);
  bool checkShadow(const Identifier *name, SourceLoc loc);
  bool checkParamList(TemplateParams params);
  bool checkOwnParams(const Identifier *name, SourceLoc loc, TemplateParams params);
  bool checkNoDefaults(TemplateParams params, const char *message);
  bool checkSameParams(TemplateParams old, TemplateParams own, SourceLoc loc, bool may_have_defaults);
  bool isOwnPattern(std::span<const TemplateArg> args, TemplateParams params);
  bool checkPartial(const Template &primary, const Template &partial, SourceLoc loc);
  bool isMoreSpecializedThanPrimary(const Template &partial);
  bool checkNameOfTemplate(const DeclScope &scope, Identifier *name, Template::Kind kind, SourceLoc loc);
  bool checkNamespaceOf(const Decl &tmpl, const char *what, SourceLoc loc);
  bool checkRedefinition(const Template &old, const Template &tmpl, SourceLoc loc);
  bool checkNameOfClass(const Identifier *name, SourceLoc loc);
  bool checkOverload(const Function &f, const Decl *first);
  void noteTemplateBody(const Template &tmpl, const Template &first, const DeclScope &scope);
  void checkTemplateBodies();
  bool checkEmptyDeclaration(const DeclSpec &spec);
  bool checkTagName(const Identifier *name, SourceLoc loc);
  bool checkUsing(const QualifiedName &q, SourceLoc loc);
  bool checkConflicts(Decl *first, Decl *target, SourceLoc loc);
  bool checkStaticMember(const DeclSpec &spec, const Declarator &d, QualType type);
  bool evaluateHere();
  bool evaluateAt(uint32_t token, DeclScope *scope);
  void parseSpecialDefinition(Function &f);
  bool parseFunctionDeclaration(DeclSpec &spec, Declarator &d, bool is_first);
  const Token *afterBody(const Token *p) const;
  const Token *openOfClass(const Token *q);
  const Token *endOfMember(const Token *q, const Token *&body);
  void checkUnexpandedPacks();
  // Whether there is a `k` between them, outside of other brackets.
  bool contains(const Token *q, const Token *end, Tok k) const {
    while (q < end && !q->is(k))
      q = afterBracket(q) == q ? q + 1 : afterBracket(q);
    return q < end;
  }
  void beginBody(Function &f, Declarator &d);
  void createThis(Function &f);
  void parseBodyOf(Function &f);
  void parseFunctionStatements(Function &f);
  void finishFunction(Function &f);
  void setResultType(Function &f, QualType result);
  void deduceResult(Function &f);
  void emitFunction(Function &f);
  uint32_t nextLocalNumber(const Identifier *name);
  Variable *declareVariableCXX(DeclSpec &spec, Declarator &d);
  bool isTopConst(QualType t);
  void defineStatic(Variable &v, SourceLoc loc, std::vector<NodeId> *out);
  bool isInternalVariable(const DeclSpec &spec, QualType type, const DeclScope &scope);
  void parseVariableInitializer(DeclSpec &spec, Declarator &d, Variable &v, std::vector<NodeId> *out);
  NodeId parseInitializerOf(QualType &type, SourceLoc loc, bool is_constant);
  void ensureInitializer(Variable &v);
  void finishUnitCXX();
  void checkUndefined(std::span<const Entity *const> used);
  void findDynamicInitializers(size_t &num_done);
  void variablesOfTemplates(const Body &b, NodeId id, std::vector<Variable *> &list);
  bool needsInitializer(const Variable &v);
  bool emitInitializers();
  void setThread(Variable &v, const DeclSpec &spec);
  void defineThreadInitializer(const std::vector<NodeId> &variables, bool has_guard = true);
  void defineInitializer(const std::vector<NodeId> &statements, uint32_t priority);

  // Classes.cpp: definitions of classes, special members
  Record *createRecord(Identifier *name, bool is_union, SourceLoc loc, DeclScope *scope);
  void skipClassBody();
  void declareElaborated(const Token *begin, const Token *end);
  QualType parseRecordCXX(DeclSpec &spec);
  void parseBases(Record &r, bool may_wait);
  void defineRecord(Record &r, Attributes &attrs, bool is_instance = false, bool may_wait = false);
  void parseOutlined(ClassState &c);
  OutlineEntry::Waits waitsFor(const OutlineEntry &e);
  void endEntry(const OutlineEntry &e);
  bool markRead(PendingMembers &p, uint32_t number);
  void readEntry(const DeclScope &scope, uint32_t number);
  bool isFunction(const OutlineEntry &e);
  bool waitForName();
  void readDeclaration(const DeclScope &scope, uint32_t number);
  bool defineWaiting(Record &r);
  void readDefinitionsOf(const DeclScope *scope, const Identifier *name);
  void readWaiting(const DeclScope &scope, const Identifier *id);
  // With a number of arguments: not the functions that cannot have them.
  void readPending(const DeclScope &scope, const Identifier *id, size_t num_args = ~size_t(0),
                   bool with_explicit = true);
  // `only_user`: nothing of system headers, whose unused declarations are not checked.
  void readAllPending(const DeclScope &scope, bool only_user = false);
  void skipInitializer();
  const Token *afterTemplateArgs(const Token *open, bool *half = nullptr);
  bool isCastKeyword(Tok k);
  void parseMember(ClassState &c);
  bool namesParameter(const Token *p) const;
  bool parseMemberFunction(ClassState &c, DeclSpec &spec, Declarator &d);
  void failWithoutType(const Declarator &d);
  void findOverridden(Function &f);
  void parseStaticMember(DeclSpec &spec, Declarator &d);
  void parseField(ClassState &c, DeclSpec &spec, Declarator &d);
  bool checkConcrete(QualType type, SourceLoc loc, const char *what = nullptr);
  void forgetUnsupported();
  void noteUse(const Decl *d);
  void noteUses(const Body &b, NodeId id);
  void checkUnreadInitializers(size_t first_function, size_t first_field, bool is_local);
  void checkUnreadBodies();
  void readDeferred(Function &f);
  bool readFieldType(ClassState &c, QualType type);
  bool completeRecord(Record &r);
  bool readNames(Record &r);
  void noteMembers(ClassState &c);
  void completeSubobjects(const ClassState &c);
  void finishWaiting(Record &r);
  const Function *selectSpecial(const Record &r, SpecialMember kind, bool is_const, bool on_const = false);
  bool takesVolatile(const Record &r, bool is_assignment);
  bool isAccessibleFrom(const Function &f, const Record &r, const Field *field);
  void finishDefaulted(Function &f);
  void finishDefaultedLater(Function &f, SourceLoc loc);
  Function *declareImplicit(Record &r, SpecialMember kind, bool is_const);
  void checkDefaultedComparison(const Function &f);
  bool comparesMembers(Function &f);
  std::vector<Function *> declareImplicitEqual(Record &r, std::span<const Decl *const> friends);
  Function *cloneFunction(const Function &g, SourceLoc loc);
  void declareImplicitMembers(ClassState &c);
  void finishRecord(ClassState &c, const Attributes &attrs, SourceLoc loc);
  Overrider overriderOf(const Record &r, const Function &f);
  bool hasPureFunction(const Record &r);
  bool isInTemplate(const Record &r);
  bool isInTemplate(const Function &f);
  bool isOfTemplate(const Variable &v);
  bool parseNoexceptCondition();
  bool isNoexcept(const Function &fn);
  bool canThrow(const Body &b, const Node &n);
  NodeId thisPointer(SourceLoc loc);
  NodeId thisObject(SourceLoc loc);
  void parseMemberInitializers(Record &r, MemberInits &inits);
  NodeId memberValue(QualType type, const Token *at_token, SourceLoc loc, int32_t pack_index, bool is_base = false);
  NodeId defaultMemberValue(const Field &f, SourceLoc loc, bool is_full = true);
  NodeId copyOfPart(QualType type, NodeId other, bool is_move, SourceLoc loc, bool with_explicit = true);
  unsigned other_quals(NodeId n);
  NodeId initializeStatement(NodeId object, NodeId value, unsigned flags, SourceLoc loc);
  void markBaseVariant(NodeId value);
  NodeId destroyLater(NodeId object, unsigned flags, SourceLoc loc);
  bool isAddressOfTemporary(NodeId e);
  void initializeFields(const Record &r, NodeId object, MemberInits &inits, NodeId other, bool is_move,
                        std::vector<NodeId> &out, SourceLoc loc);
  void initializeMembers(Function &f, std::vector<NodeId> &out, NodeId other = NodeId::None, bool is_move = false);
  bool isDestructorEmpty(const Record &r, bool is_field) const;
  void destroyMembers(Function &f, std::vector<NodeId> &out);
  void useDestructor(const Record &r, SourceLoc loc, std::string_view what = "temporary of type");
  void assignMembers(Function &f, std::vector<NodeId> &out);
  const Function *overriderIn(const Record &r, const Function &f);
  void synthesizeBody(Function &f);
  void inheritConstructors(Record &r, Record &base, SourceLoc loc);
  void completeOwnRecord(Record &r, std::span<Field *const> fields, SourceLoc loc);
  NodeId forwardParameter(Variable &p, SourceLoc loc);
  NodeId forwardToInherited(Function &f, Function &g, SourceLoc loc);

  // Initialization.cpp: initialization, conversion of values, auto
  NodeId parseInitializerClause();
  NodeId parseBracedList();
  NodeId bracedList(std::span<const NodeId> items, SourceLoc loc);
  std::vector<NodeId> listOf(NodeId list);
  QualType initializerListElement(QualType t);
  bool needsDestructor(QualType t);
  NodeId materialize(NodeId value, SourceLoc loc);
  NodeId objectOf(NodeId e, SourceLoc loc);
  NodeId fullExpression(NodeId e);
  NodeId toXValue(NodeId e, SourceLoc loc);
  NodeId referTo(NodeId value, SourceLoc loc);
  NodeId addressOfObject(NodeId e, SourceLoc loc);
  bool isBitField(NodeId e);
  uint32_t bitWidthOf(NodeId e);
  void extendTemporaries(NodeId e, bool is_static);
  bool refersToTemporary(NodeId e);
  NodeId constantMemberPointer(QualType type, SourceLoc loc);
  NodeId nullMemberPointer(NodeId e, QualType type, SourceLoc loc);
  NodeId applyStandard(NodeId e, QualType to, SourceLoc loc);
  Conversion conversionToValue(NodeId e, QualType type);
  NodeId convertByFunction(NodeId e, const Conversion &c, QualType type, SourceLoc loc);
  std::string conversionProblem(const char *what, QualType type, NodeId e);
  NodeId noConversion(NodeId e, QualType type, const char *what, SourceLoc loc);
  NodeId convertCopy(QualType type, NodeId e, const char *what, SourceLoc loc);
  NodeId copyClass(QualType type, NodeId e, SourceLoc loc, bool with_explicit = false);
  void failToBind(QualType type, NodeId e, SourceLoc loc);
  NodeId bindReference(QualType type, NodeId e, SourceLoc loc, bool with_explicit = false);
  NodeId contextualBool(NodeId e);
  NodeId defaultArgument(Variable &p, SourceLoc loc);
  void convertArguments(Function &f, std::span<const NodeId> args, std::vector<NodeId> &out, SourceLoc loc);
  void noteTemporary(QualType type, SourceLoc loc);
  NodeId passedArgument(QualType type, NodeId e);
  NodeId variadicArgument(NodeId e);
  NodeId constructWith(Function &f, QualType type, std::span<const NodeId> args, SourceLoc loc);
  // At least those that can have so many arguments.
  void constructorsOf(const Record &r, size_t num_args, bool with_explicit, std::vector<Decl *> &out);
  NodeId constructFrom(QualType type, std::span<const NodeId> args, bool with_explicit, SourceLoc loc);
  Function *listConstructor(Record &r, NodeId list, bool with_explicit, bool &is_ambiguous, bool *takes_list = nullptr);
  bool hasDefaultValue(QualType type);
  NodeId initializeDefault(QualType type, SourceLoc loc);
  NodeId zeroValue(QualType type, SourceLoc loc);
  bool hasMemberPointer(QualType type);
  NodeId zeroWithMemberPointers(QualType type, SourceLoc loc);
  NodeId initList(QualType type, std::span<const Init> entries, SourceLoc loc, NodeId object = NodeId::None);
  NodeId initializeValue(QualType type, SourceLoc loc);
  NodeId initialize(QualType &type, NodeId e, InitKind kind, SourceLoc loc);
  NodeId initializeArray(QualType &type, NodeId e, SourceLoc loc, bool checks_narrowing = true);
  NodeId retypeString(NodeId e, QualType element);
  void addEntry(AggregateState &s, uint64_t offset, const Field *bit_field, NodeId value);
  void aggregatePart(AggregateState &s, QualType type, uint64_t offset, const Field *bit_field,
                     std::span<const NodeId> items, size_t &index, SourceLoc loc);
  void aggregateElements(AggregateState &s, QualType type, uint64_t offset, std::span<const NodeId> items,
                         size_t &index, bool has_braces, SourceLoc loc);
  NodeId memberOfAggregate(AggregateState &s, const Field &f, SourceLoc loc);
  NodeId initializeEmpty(QualType type, SourceLoc loc);
  NodeId aggregateList(QualType type, std::span<const NodeId> items, SourceLoc loc, bool checks_narrowing);
  bool canInitializeAggregate(QualType type, std::span<const NodeId> items);
  NodeId makeInitializerList(QualType type, QualType element, NodeId list, SourceLoc loc);
  NodeId initializeList(QualType type, NodeId list, InitKind kind, SourceLoc loc);
  void checkNarrowing(NodeId e, QualType type);
  enum class Narrowing { None, Type, Value };
  Narrowing narrowing(NodeId e, QualType type, ConstantValue &v);
  NodeId initializeDirect(QualType type, std::span<const NodeId> args, SourceLoc loc, bool is_base = false);
  bool containsAuto(QualType t);
  QualType replaceAuto(QualType t, QualType with);
  QualType deduceAuto(QualType type, NodeId e, SourceLoc loc);
  bool checkDeduced(QualType type, QualType with, SourceLoc loc);
  // The name of a template without arguments, where a type is.
  static bool isDeducedClass(QualType type) {
    return type->kind == TypeKind::TemplateId && type->args.empty() &&
           static_cast<const Template *>(type->decl)->template_kind == Template::Class;
  }
  void checkSameAuto(DeclSpec &spec, QualType declared, QualType type, const Identifier *name, SourceLoc loc);
  void deduceInitialized(QualType &type, std::span<const NodeId> args, bool is_list, InitKind kind, SourceLoc loc);
  QualType decltypeOf(NodeId e);

  // CXXDeclarators.cpp: names, parameters, enumerations
  bool isConstructorName() const;
  QualType parseNamedType();
  QualType parseImpliedTypename();
  bool isFreeParameter() const;
  bool checkTypeConcept(const Template &tmpl, const Token *p, const Token *after);
  // The class or namespace around it.
  static const DeclScope *outerDeclScope(const DeclScope *s) {
    while (s->kind != DeclScope::Class && s->kind != DeclScope::Namespace && s->parent)
      s = s->parent;
    return s;
  }
  // A variable, or a template for some.
  static bool isVariableName(const Decl &d) {
    return d.kind == DeclKind::Variable ||
           (d.kind == DeclKind::Template && static_cast<const Template &>(d).template_kind == Template::Variable);
  }
  std::string spellingOfName(const Token *p, const Token *end) const;
  bool isMemberPointerAt(const Token *p);
  QualType parseMemberPointer(QualType base);
  bool isNestedDeclarator(const Token &after, bool is_abstract_allowed);
  bool noteMember(QualType scope);
  QualType parseDeclaratorName(QualType base, Declarator &d);
  bool parseParameter(std::vector<Variable *> &params, std::vector<QualType> &param_types,
                      bool is_pack_element = false);
  std::vector<Decl *> namesOfBlocks(const Token *q, const Token *end, unsigned depth);
  void noteDefaultNames(std::span<Variable *const> params, std::span<PackDecl *const> packs);
  bool parseParameterList(std::vector<Variable *> &params, std::vector<QualType> &param_types,
                          std::vector<PackDecl *> &packs);
  void bindParameters(Function &f);
  void parseNoexceptSpecifier(Declarator &d, bool &is_noexcept);
  QualType parseParametersCXX(QualType result, Declarator &d, bool is_direct);
  NodeId arrayBound(NodeId e, const Identifier *name = nullptr);
  QualType parseArrayBounds(QualType element);
  QualType parseEnumCXX(DeclSpec &spec);
  void declareTypedefCXX(DeclSpec &spec, Declarator &d, QualType type);
  void parseLocalDeclarationCXX(std::vector<NodeId> &out);

  // CXXExpressions.cpp
  bool isInLambda() const;
  std::span<const Capture> currentCaptures() const;
  NodeId captureObject(const Capture &c, SourceLoc loc);
  QualType typeInContext(const Variable &v, const ParseContext &context);
  QualType typeInLambda(const Variable &v, const Lambda &l, bool is_const);
  Capture &addCapture(const Variable *v, QualType type, SourceLoc loc);
  NodeId captureVariable(const Variable &v, SourceLoc loc);
  void captureConstant(NodeId e);
  void captureConstants();
  NodeId readConstant(NodeId load);
  QualType thisTypeIn(const ParseContext &c);
  // The type of *this; "restrict" belongs to the pointer.
  static QualType objectOf(const Function &f) {
    return f.parent->type.with(f.type->method_quals & ~unsigned(QualType::Restrict));
  }
  NodeId captureThis(SourceLoc loc);
  NodeId nameBinding(const Variable &v, SourceLoc loc);
  NodeId cloneAlias(const Body &from, NodeId id, SourceLoc loc);
  NodeId nameVariable(const Variable &cv, SourceLoc loc);
  bool mayAccess(const Record &owner, Access access);
  bool mayUseMember(const Record &r, const Decl &d, const Record &owner, std::optional<Access> &access);
  bool checkBaseAccess(const Record &derived, const Record &base, SourceLoc loc);
  bool checkAccess(const Decl &d, SourceLoc loc, const Record *naming = nullptr);
  void noteNamedType(const Decl *d, SourceLoc loc, const Record *naming = nullptr);
  void checkNamedTypes(Decl *entity);
  std::string nameOf(const Decl &d);
  static std::string nameOf(SpecialMember kind);
  NodeId memberOf(NodeId object, const Field &f, SourceLoc loc);
  NodeId accessField(NodeId object, const Field &f, SourceLoc loc);
  NodeId overloadSet(Decl *d, NodeId object, const std::vector<TemplateArg> *args, unsigned flags, SourceLoc loc);
  NodeId memberConstant(const Decl &d, SourceLoc loc);
  NodeId nameDecl(Decl *first, QualifiedName &q, NodeId object, bool is_operand, SourceLoc loc);
  NodeId parseNameCXX();
  static bool isPlaceholder(const Decl &d);
  void failDeleted(const Function &f, SourceLoc loc);
  bool noteUse(Function &f, SourceLoc loc, const Record *naming = nullptr);
  NodeId addressOfFunction(Function &f, unsigned flags, SourceLoc loc);
  NodeId functionValue(Function &f, unsigned flags, SourceLoc loc);
  NodeId resolveName(NodeId e);
  NodeId finishCall(NodeId callee, QualType type, std::span<const NodeId> args, SourceLoc loc);
  NodeId buildCall(Function &f, NodeId object, std::span<const NodeId> args, SourceLoc loc, bool is_qualified = false,
                   const Record *naming = nullptr);
  NodeId callMember(Function &f, NodeId object, std::span<const NodeId> args, SourceLoc loc, bool is_qualified = false,
                    const Record *naming = nullptr);
  NodeId callValue(NodeId callee, std::vector<NodeId> &args, SourceLoc loc);
  NodeId callCXX(NodeId callee, std::vector<NodeId> &args, SourceLoc loc);
  NodeId parseMemberCXX(NodeId e, bool is_arrow);
  // No node calls a trivial function, but noexcept asks about it.
  void noteDropped(const Function &f, SourceLoc loc);
  NodeId destroyNode(NodeId object, bool is_qualified, SourceLoc loc);
  NodeId unaryCXX(Tok op, NodeId e, SourceLoc loc);
  NodeId updateCXX(Tok op, NodeId e, SourceLoc loc, bool is_postfix);
  bool compositePointer(NodeId &a, NodeId &b, SourceLoc loc);
  NodeId builtinBinary(NodeKind op, NodeId a, NodeId b, SourceLoc loc);
  NodeId memberAccess(NodeId a, NodeId b, bool is_arrow, SourceLoc loc);
  NodeId binaryOperator(Tok op, NodeId a, NodeId b, SourceLoc loc);
  NodeId commaCXX(NodeId a, NodeId b, SourceLoc loc);
  NodeId subscriptCXX(NodeId a, std::vector<NodeId> &index, SourceLoc loc);
  NodeId assignCXX(NodeId a, NodeId b, SourceLoc loc);
  NodeId compoundAssignCXX(Tok op, NodeId a, NodeId b, SourceLoc loc);
  NodeId conditionalCXX(NodeId c, NodeId a, NodeId b, SourceLoc loc);
  NodeId staticCastBack(NodeId e, QualType type, SourceLoc loc);
  NodeId adjustMemberPointer(NodeId e, QualType type, SourceLoc loc);
  NodeId staticCast(NodeId e, QualType type, SourceLoc loc, bool with_other = true);
  NodeId constCast(NodeId e, QualType type, SourceLoc loc, bool is_c_style = true);
  void failSmaller(QualType type, SourceLoc loc);
  NodeId reinterpretCast(NodeId e, QualType type, SourceLoc loc);
  NodeId qualifyValue(NodeId value, QualType type);
  NodeId castCXX(NodeId e, QualType type, SourceLoc loc);
  NodeId dynamicCast(NodeId e, QualType type, SourceLoc loc);
  NodeId parseNamedCast();
  NodeId parseConstruction(QualType type, SourceLoc loc);
  NodeId construction(QualType &type, SourceLoc loc);
  bool checkConstructed(QualType type, bool is_empty, SourceLoc loc);
  void declareAllocation(Tok op, bool is_array, std::span<const QualType> params);
  void declareOperatorsNew();
  QualType alignmentType();
  Function *findDelete(QualType type, bool is_array, bool is_global, unsigned &flags, SourceLoc loc,
                       bool may_destroy = true);
  uint32_t cookieSize(QualType type);
  QualType parseNewType(NodeId &count);
  NodeId parseNew(bool is_global);
  NodeId parseDelete(bool is_global);
  NodeId contextualInteger(NodeId e);
  NodeId parseThrow();
  const Variable *movableVariable(NodeId e);
  NodeId moveIfPossible(QualType type, NodeId e, SourceLoc loc);
  QualType typeInfoType(SourceLoc loc);
  NodeId parseTypeid();
  bool throwsSince(uint32_t start);
  void markUnevaluated(uint32_t start);
  void checkTemporaries(uint32_t start, NodeId top = NodeId::None);
  bool isDestroyedQuietly(NodeId e);
  NodeId parseNoexcept();

  // ConstantEvaluation.cpp
  const Body *bodyOf(const Function &f) override;
  void findInitializer(Variable &v);
  bool readInitializer(const Variable &v) override;
  const Variable *capturedVariable(const Field &f) override;
  bool settle(Body &b, ConstantValue &value);
  bool evaluate(const Body &b, NodeId n, ConstantValue &value);
  bool constantInteger(NodeId e, __int128 &value);
  std::string evaluationNote() const;
  bool isImmediateCall(const Function &f) const;
  NodeId evaluateImmediate(NodeId e, SourceLoc loc);
  NodeId constantNode(const ConstantValue &value, QualType type, SourceLoc loc);
  bool collectParts(ConstantObject &o, QualType type, uint64_t at, std::vector<Init> &out, SourceLoc loc);
  NodeId objectNode(ConstantObject &o, QualType type, SourceLoc loc);
  bool isUsableInConstants(Variable &v);
  bool constantOf(Variable &v, ConstantValue &value);
  bool foldInitializer(Variable &v);
  bool checkConstant(Variable &v);
  bool needsDynamicInitialization(Variable &v);
  bool isConstantInitializer(const Body &b, NodeId id);

  // CXXPrimary.cpp
  bool isCastAt(bool is_operand = false);
  NodeId parseIdentifierCXX();
  NodeId parsePrimaryCXX();
  // The values of __PRETTY_FUNCTION__ and __func__.
  std::string prettyFunction(const hir::Function &f);
  std::string plainName(const hir::Function &f);
  NodeId literalOperator(std::string_view suffix, std::span<const NodeId> args, SourceLoc loc);
  NodeId literalOperatorOfNumber(const std::string &text, SourceLoc loc);
  NodeId parseOffsetofCXX(QualType type, SourceLoc loc);
  bool offsetIn(NodeId object, int64_t &offset);
  NodeId parseBitCast();

  // CXXStatements.cpp
  bool isDeclarationCXX(const Token *start);
  NodeId parseConditionCXX(std::vector<NodeId> &out, bool is_switch, bool may_init);
  const Token *afterStatement(const Token *p) const;
  template <class Fn> NodeId scopedStatement(SourceLoc loc, Fn parse);
  NodeId labelled(NodeId s, uint32_t first_label);
  NodeId parseSubstatement(bool is_controlled = false);
  NodeId parseIfCXX();
  NodeId parseSwitchCXX();
  NodeId loopBody(std::vector<NodeId> &declarations, NodeId c, NodeId step, uint32_t inner, SourceLoc loc);
  NodeId parseWhileCXX();
  NodeId parseForCXX();
  Variable *declareHidden(QualType type, NodeId value, SourceLoc loc, std::vector<NodeId> &out);
  NodeId parseRangeFor(SourceLoc loc, bool has_init);
  void parseStructuredBinding(DeclSpec &spec, std::vector<NodeId> *out);
  void parseBindings(DeclSpec &spec, NodeId value, std::vector<NodeId> *out);
  Variable *createBinding(const DeclSpec &spec, QualType type, Identifier *name, SourceLoc loc, bool is_block);
  void initializeBinding(Variable &v, NodeId value, std::vector<NodeId> *out);
  void bindParts(const DeclSpec &spec, Variable &object, std::span<const std::pair<Identifier *, SourceLoc>> parts,
                 std::vector<NodeId> *out);
  NodeId parseTry();
  NodeId parseHandlers(NodeId tried, SourceLoc loc, bool is_structor, bool is_function = false);
  NodeId parseReturnCXX();
  NodeId returnValue(NodeId e, SourceLoc loc);
  void parseDiscarded();
  bool checkFallthrough(const Token *start);
  QualType parseDecltype();
  void bindParameter(Variable *p);

  // Lambda.cpp
  bool isLambdaAt(const Token *open) const;
  void parseCaptures(Lambda &l);
  NodeId captureValue(const Capture &c, SourceLoc loc);
  void setLambdaNumber(Record &r, const std::string &signature);
  NodeId parseLambda();
  Lambda lambdaOf(Record &r);
  void enterOwnVariables(const Lambda &l);
  std::vector<Decl *> ownNames(const Lambda &l);
  void declareAgain(Decl *d, DeclScope &s);
  void parseLambdaDeclarator(const Lambda &l, DeclSpec &spec, Declarator &d);
  bool isGenericLambda() const;
  DeclScope *localNames(const Lambda &l, const Token *p, const Token *end, std::vector<const Decl *> &named);
  void captureNamed(Lambda &l, std::span<const Decl *const> named, SourceLoc loc);
  NodeId parseGenericLambda(Lambda &l, SourceLoc loc);
  NodeId finishLambda(Lambda &l, SourceLoc loc);
  Function &createLambdaConversion(Function &op);
  Function *genericLambdaConversion(const Record &r, QualType to);
  void synthesizeLambdaFunction(Function &f, std::vector<NodeId> &statements);

  // Packs.cpp
  bool mayOpenTemplateArgs(const Token *p) const;
  void setPackIndex(int32_t index);
  Decl *elementOfPack(Decl *d);
  const Token *endOfElement(const Token *p, const Token *list_end);
  void findPacks(const Token *p, const Token *end, std::vector<const PackDecl *> &found);
  const Token *ellipsisAfter(const Token *start);
  size_t packSize(const Token *start, const Token *end);
  NodeId parseSizeofPack();
  const Token *ellipsisOfFold(const Token *p, const Token *close);
  NodeId parseFoldOrExpression(unsigned &paren);
  int32_t currentPackIndex() const { return pack_index; }
  // Calls `fn` for each element if an ellipsis follows what it reads at `start`; returns false otherwise.
  template <class Fn> bool forEachExpansion(const Token *start, Fn fn) {
    const Token *dots = ellipsisAfter(start);
    if (!dots)
      return false;
    const size_t size = packSize(start, dots);
    for (size_t i = 0; i != size && !failed(); ++i) {
      const PackIndexGuard guard(*this, i);
      t = start;
      fn();
      if (!failed() && t != dots)
        fail(t->loc, "expected '...'");
    }
    if (!failed())
      t = dots + 1;
    return true;
  }
  // One element of a list, or those of an expansion.
  template <class T, class Fn> void parseExpandable(std::vector<T> &items, Fn fn) {
    if (!num_packs || !forEachExpansion(t, [&] { items.push_back(fn()); }))
      items.push_back(fn());
  }

  // Comparisons.cpp
  bool isDefaultedComparison(const Function &f);
  QualType orderingType(std::string_view name, SourceLoc loc);
  NodeId threeWay(NodeId a, NodeId b, SourceLoc loc);
  bool orderingValue(Variable &v, __int128 &value);
  bool hasOperator(Tok op, NodeId a, NodeId b);
  void compareMembers(Function &f, std::vector<NodeId> &statements);
  NodeId returnedCopy(QualType type, Variable &v, SourceLoc loc);

  // Templates.cpp
  struct ParamLists;
  void parseTemplate(ClassState *c);
  bool checkFriendMember(QualType scope, const ParamLists &l, SourceLoc loc);
  DeclScope *createScope(DeclScope *parent);
  Decl *declarationOf(Identifier *name, const TemplateArg &a);
  void bindArgument(DeclScope &s, const TemplateParam &p, const TemplateArg &a);
  DeclScope *bindArguments(DeclScope *parent, TemplateParams params, std::span<const TemplateArg> args);
  Template *dependentTemplate(QualType name);
  Template *paramTemplate(unsigned level, unsigned index, Identifier *name);
  TemplateArg dependentArg(const TemplateParam &p, unsigned level, unsigned index);
  TemplateArg packOf(std::span<const TemplateArg> elements);
  Template *conceptAt(const Token *p, const Token *&after, bool *half = nullptr);
  TemplateParam parseTemplateParam(unsigned level);
  bool parseFixedPack(unsigned level, TemplateParam &p);
  void parseTemplateParams(unsigned level, std::vector<TemplateParam> &params);
  TemplateParams copyParams(std::span<const TemplateParam> params);
  bool hasTrailingResult(const Token *p);
  QualType inventedType(const Token *constraint);
  const Decl *dependentDecl(const Token *p);
  bool isDependent(const Token *p, const Token *end);
  static std::string_view spellingOf(const Token &p);
  bool expandKnown(const Token *dots, std::vector<TemplateArg> &args);
  Identifier *canonicalText(const Token *p, const Token *end);

  // Encoding.cpp: expressions in names
  std::span<const EncodedPart> encode(const Token *from, const Token *to, bool is_clause = false);
  std::span<const EncodedPart> encodeConstraint(const Token *from, const Token *to);
  Identifier *encodedText(const Token *p, const Token *end);
  DeclScope *declareMembers(const Token *open, uint32_t end, DeclScope *scope, Record &owner);
  void encodeConstraints(Function &f, const Template *tmpl);
  void encodeConstraintsIn(const Decl &d);
  QualType dependentMember(const Token *p, const Token *end);
  TemplateArg dependentValue(const Token *p, const Token *end);
  TemplateArg parseTemplateArg(const TemplateParam *p);
  TemplateArg templateArgOf(const TemplateParam *p, NodeId e, SourceLoc loc);
  bool argumentOf(NodeId e, QualType type, TemplateArg &a);
  QualType typeOfValueParam(const TemplateParam &p, DeclScope *scope, int64_t element = -1);
  bool convertArgument(const TemplateParam &p, QualType type, TemplateArg &a);
  bool checkTemplateArgument(const TemplateParam &p, const Template &a, DeclScope *outer, SourceLoc loc);
  TemplateArg defaultTemplateArg(const Template &tmpl, const TemplateParam &p, QualType type,
                                 std::span<const TemplateArg> before);
  bool completeArgs(const Template &tmpl, std::span<const TemplateArg> given, std::vector<TemplateArg> &out,
                    SourceLoc loc);
  Record *classInstance(Template &tmpl, std::span<const TemplateArg> args, SourceLoc loc);
  const Template *choosePattern(const Template &primary, std::span<const TemplateArg> args,
                                std::vector<TemplateArg> &pattern_args, SourceLoc loc);
  void readClass(Record &r, uint32_t key, uint32_t body_token, DeclScope *scope);
  void readClassHere(Record &r, uint32_t body_token, bool is_instance);
  bool isMemberOfPattern(const MemberDefinition &d, TemplateParams params, const Template &pattern);
  template <class Fn> bool forEachDefinition(Record &owner, Identifier *name, Fn fn);
  bool readDefinition(Function &f, uint32_t token, DeclScope *scope);
  void parseDeclaration(DeclSpec &spec, Declarator &d);
  bool isSameFunction(const Function &f, QualType type, uint32_t requires_token);
  bool hidesInherited(const Decl &own, const Decl &other);
  const Template *definitionOf(Template &tmpl);
  Variable *createVariableInstance(Template &tmpl, std::span<const TemplateArg> args, DeclSpec &spec, Declarator &d);
  Template *createTemplate(Template::Kind kind, Identifier *name, SourceLoc loc, const ParamLists &l, DeclScope *scope);
  TemplateParams mergeParams(TemplateParams old, TemplateParams own, bool is_definition);
  void addOuterPartials(Template &tmpl);
  void addPartial(Template &primary, Template &partial, std::span<const TemplateArg> pattern, uint32_t token);
  bool isClassTemplate(const Token *p);
  bool isGuide();
  void parseGuideDeclaration(DeclSpec &spec, Declarator &d);
  // For a specialization or an explicit instantiation.
  Function *findSpecialized(Declarator &d, bool is_instantiation);
  Function *instantiateFunction(Template &tmpl, std::span<const TemplateArg> args);
  Function *inheritConstructor(Record &r, Function &g, SourceLoc loc);
  static void specializeMember(Template &tmpl, const DeclScope *scope);
  void parseClassTemplate(ClassState *c, ParamLists &lists, bool is_friend);
  void parseGuide(ParamLists &lists);
  void parseGuideHere();
  void parseTemplateDeclaration(ClassState *c, ParamLists &lists);
  void skipDeclaration();
  void addDefinition(ParamLists &lists, QualType scope, Identifier *name, bool is_class, uint32_t first_token,
                     uint32_t body_token, uint32_t pattern_token);
  void addFriend(ClassState &c, const Decl *d);
  bool isAbbreviated(const Declarator &d);
  void parseAbbreviated(ClassState *c, const Token *start);
  void parseExplicitInstantiation(bool is_extern, SourceLoc loc);
  std::vector<Decl *> membersInOrder(const Record &r);
  void instantiateMembers(Record &r, bool is_extern);
  // With their places: definitions of them have to come.
  std::vector<std::pair<const Function *, SourceLoc>> explicit_instantiations;
  void noteExplicitInstantiation(Entity &e, bool is_extern);
  bool isStructural(QualType type);
  bool objectArgument(NodeId e, TemplateArg &a);
  Instance *createInstance(const Template *from, std::span<const TemplateArg> args);

  // Deduction.cpp
  struct Deduction;
  bool isPattern(QualType t);
  bool isPattern(const TemplateArg &a);
  bool deduceArguments(Deduction &d, const Function &g, std::span<const NodeId> args);
  // An alias template and the class that it names, in terms of its own parameters.
  struct AliasPattern {
    Template *alias = nullptr;
    QualType type;

    Template *classTemplate() const {
      const Decl *d = type->isRecord() ? type->record->instance->from : type->decl;
      return static_cast<Template *>(const_cast<Decl *>(d));
    }
    std::span<const TemplateArg> args() const { return type->isRecord() ? type->record->instance->args : type->args; }
  };
  bool deduceClassArgs(const Template &tmpl, const Template &guide, std::span<const NodeId> args,
                       const AliasPattern &alias, std::vector<TemplateArg> &out);
  void presetArgs(Deduction &d, const Template &guide, const AliasPattern &alias);
  Function *deduceGuide(Template &guide, std::span<const NodeId> args, const AliasPattern &alias);
  AliasPattern patternOfAlias(Template &alias);
  QualType classOfAlias(Deduction &d, const AliasPattern &alias);
  bool isInstanceOf(const AliasPattern &alias, QualType type);
  void completeFromAlias(const AliasPattern &alias, std::vector<TemplateArg> &args);
  bool deduceParam(Deduction &d, unsigned index, const TemplateArg &a);
  bool deduceList(Deduction &d, std::span<const TemplateArg> p, std::span<const TemplateArg> a);
  bool hasTypeOfParam(const Deduction &d, unsigned index, const TemplateArg &a);
  bool deduceBound(Deduction &d, const TemplateArg &p, const TemplateArg &a);
  bool deduceArg(Deduction &d, const TemplateArg &p, const TemplateArg &a);
  bool deduceFromValue(Deduction &d, unsigned index, const TemplateArg &a);
  bool deduceTypes(Deduction &d, std::span<const QualType> p, std::span<const QualType> a);
  template <class Fn> bool deduceExpansion(Deduction &d, const TemplateArg &pattern, size_t count, Fn fn);
  bool deduceType(Deduction &d, QualType p, QualType a, bool is_exact = true);
  bool deduceArgument(Deduction &d, QualType p, NodeId e);
  static bool hasDeducible(const Deduction &d, QualType t, bool is_in_expansion = false);
  bool deduceFromBases(Deduction &d, QualType p, const Record &r);
  bool deducePattern(const Template &partial, std::span<const TemplateArg> args, std::vector<TemplateArg> &out);
  bool givesArguments(const Template &partial, DeclScope *scope, std::span<const TemplateArg> args,
                      bool has_dependent = false);
  bool isMoreSpecializedPattern(const Template &a, const Template &b);
  bool addExplicitArgs(Deduction &d, std::span<const TemplateArg> args);
  Function *finishDeduction(Deduction &d, Template &tmpl);

  // Constraints.cpp
  bool evaluateConstraint(bool is_clause);
  bool evaluateConjunction(bool is_clause, bool is_skipped);
  bool isAtomInParentheses(const Token *p);
  bool evaluateAtom(bool is_clause, bool is_skipped);
  bool isCallInClause();
  void skipAtom(bool is_clause);
  bool checkTypeConstraint(QualType type);
  bool checkConstraintAt(uint32_t token, DeclScope *scope, Function *f);
  bool satisfiesParams(const Template &tmpl, std::span<const TemplateArg> args, DeclScope *scope);
  // The normal form of a constraint. The text of an atom has its place and what stands for its parameters.
  struct NormalForm {
    enum Kind : uint8_t { Atom, And, Or } kind;
    std::string text;
    std::vector<NormalForm> parts;

    bool holds(const std::set<std::string_view> &atoms) const;
  };
  struct ParamText;
  const Token *endOfTemplateArg(const Token *p);
  const Decl *declOfText(const Token *&p, const Token *end);
  void addArgTexts(const Token *p, const Token *end, std::span<const ParamText> params,
                   std::vector<std::string> &texts);
  void addConceptArgs(const Token *p, const Token *after, std::span<const ParamText> params,
                      std::vector<std::string> &texts);
  NormalForm normalize(uint32_t token, bool is_clause, std::span<const ParamText> params);
  NormalForm normalizeConcept(const Template &tmpl, std::span<const std::string> texts);
  NormalForm normalFormOf(const Template *tmpl, const Function *f);
  static bool subsumes(std::vector<const NormalForm *> rest, std::set<std::string_view> atoms, const NormalForm &b);
  static int compareForms(const NormalForm &a, const NormalForm &b);
  int compareTemplateConstraints(const Template &a, const Template &b);

  // TypeTraits.cpp
  bool isTypeTransform(const Token *p) const;
  QualType parseTypeTransform();
  NodeId valueOfType(QualType type, SourceLoc loc);
  bool isDestructible(QualType type);
  bool isEqualityDefaulted(QualType type, SourceLoc loc);
  // Whether a class is equal if its parts are, down to the last class.
  bool isEqualityOfParts(QualType type, SourceLoc loc);
  bool isRelocatable(QualType type);
  bool bindsDirectly(QualType type, QualType from, bool with_explicit, SourceLoc loc);
  bool isConstructible(QualType type, std::span<const QualType> other, bool is_conversion, bool &is_trivial,
                       bool &is_noexcept, SourceLoc loc);
  bool isAssignable(QualType to, QualType from, bool &is_trivial, bool &is_noexcept, SourceLoc loc);

  // ClassDeduction.cpp
  Template *templateOfStd(std::string_view name);
  void addBuiltinTemplates();
  QualType typeOfBuiltinTemplate(const Template &tmpl, std::span<const TemplateArg> args, SourceLoc loc);
  void skipMember(bool has_params = false);
  Template *addGuide(Template &tmpl, std::span<const TemplateParam> params, Declarator &d, QualType type);
  void addAggregateGuide(Template &tmpl);
  Template *designatedGuide(const Template &guide, std::span<Identifier *const> names);
  Function *instantiateGuide(Template &tmpl, Template &guide, std::span<const TemplateArg> args, const Record &r,
                             std::span<const NodeId> values);
  Template *shortenedGuide(const Template &guide);
  struct GuideParam {
    QualType type;
    Identifier *name;
  };
  bool elideBraces(std::vector<GuideParam> &params, std::span<const NodeId> values);
  Template *elidedGuide(const Template &guide, std::span<const NodeId> values);
  void declareForGuides(DeclScope &scope);
  void declareTypesOf(Template &tmpl, uint32_t end, DeclScope &scope);
  void declareInjected(Template &tmpl, QualType type, DeclScope &scope);
  void parseConstructorGuide(Template &tmpl, std::span<const TemplateParam> params);
  void addConstructorGuides(Template &tmpl);
  QualType classOfGuide(Template &tmpl, Template &guide, std::span<const NodeId> args, const AliasPattern &alias,
                        std::vector<Candidate> &candidates, bool with_explicit);
  // `tmpl`: whose arguments they are, if that is known.
  bool parseTemplateArgs(std::vector<TemplateArg> &args, const Template *tmpl = nullptr);
  QualType typeOfTemplateId(Template &, std::span<const TemplateArg>, SourceLoc);
  void instantiateClass(Record &);
  void instantiateDefinition(Function &);
  // Whether the variable is defined.
  bool instantiateVariable(Variable &);
  Function *deduceCall(Template &, std::span<const TemplateArg>, NodeId, std::span<const NodeId>);
  Function *deduceFromType(Template &, std::span<const TemplateArg>, QualType);
  Function *deduceConversion(Template &, QualType);
  Function *specialize(Template &, std::span<const TemplateArg>);
  bool isMoreSpecialized(const Template &a, const Template &b, bool is_reversed = false, size_t num_args = ~size_t(0));
  int compareConstraints(const Function &, const Function &);
  bool satisfiesConstraints(const Function &);
  bool isSameConstraint(uint32_t a, uint32_t b, TemplateParams a_params = {}, TemplateParams b_params = {});
  std::string textWithNumbers(const Token *p, const Token *end, TemplateParams params);
  bool isSameParams(TemplateParams a, TemplateParams b);
  Record *declareClassSpecialization(QualifiedName &, bool, SourceLoc);
  Function *declareFunctionSpecialization(DeclSpec &, Declarator &);
  Variable *declareVariableSpecialization(DeclSpec &, Declarator &, QualType);
  Function *findTemplateFriend(Decl *, QualType);
  void inheritTemplate(Record &, Template &);
  const Token *dotsOfParameter(const Token *p, const Token **end = nullptr, bool *has_auto = nullptr);
  bool parseParameterPack(std::vector<Variable *> &, std::vector<QualType> &, std::vector<PackDecl *> &);
  bool isTypeTrait(std::string_view);
  NodeId parseTypeTrait();
  NodeId parseRequires();
  void skipConstraint();
  bool isSatisfied(Template &, std::span<const TemplateArg>, SourceLoc);
  Variable *variableOfTemplate(Template &, std::span<const TemplateArg>, SourceLoc);
  NodeId valueOfArgument(const TemplateArg &, SourceLoc loc);
  QualType initializerListOf(QualType, SourceLoc loc);
  QualType deduceClass(Template &, std::span<const NodeId>, bool, InitKind, SourceLoc);
  bool isDependentInitializerList(QualType);
  bool bindTuple(const DeclSpec &, Variable &, QualType, std::span<const std::pair<Identifier *, SourceLoc>>,
                 std::vector<NodeId> *);
  void expectGreater();

public:
  Parser(const ParserOptions &options, Diagnostics &diags, Arena &arena, IdentifierTable &identifiers,
         const OwnedVec<Token> &tokens, Client &client, TranslationUnit &unit);
  void run();
  TypeTable &typeTable() { return types; }
};
} // namespace lamvil::hir
