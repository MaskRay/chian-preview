//===- Unit.h - Entities, contexts and the parts of the analysis -*- C++ -*-===//
#pragma once

#include "Front/Conversions.h"
#include "Front/Tree.h"
#include "Front/Waiting.h"
#include "HIR/Builtins.h"
#include "HIR/Client.h"
#include "HIR/Interpreter.h"
#include "HIR/Layout.h"
#include "HIR/VTable.h"
#include "Lex/Diagnostics.h"
#include "Lex/Lexer.h"
#include "Lex/Literal.h"
#include "Lex/PreprocessingRecord.h"
#include "Support/Containers.h"
#include "Support/DenseMap.h"
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace lamvil::front {
using namespace hir;
using hir::DeclKind;
using hir::Field;

// Arguments of a template while they are found. Few templates have more.
using ArgList = SmallVector<TemplateArg, 4>;

class Parser;
class References;
class Unit;
struct Fn;
struct Frame;
struct Tmpl;

// An expression or statement with an error; Cx::errors has the reason. What gets one returns it.
constexpr NodeId Bad = NodeId(~1u);

// What is known of a declaration. InProgress: whoever asks now is part of a cycle.
enum class State : uint8_t { Unknown, InProgress, Known, Failed };

//===----------------------------------------------------------------------===//
// Environments
//===----------------------------------------------------------------------===//

// What the names of a tree stand for: a list from the inside out. A tree with an Env is an instance.
struct Env {
  enum Kind : uint8_t { Args, OfClass, OfFrame } kind;
  // Args: the parameters stand for themselves.
  bool is_open = false;
  // Args: of the list of parameters.
  uint16_t depth = 0;
  // The lists here and outside that are open, or have an argument that depends on parameters.
  DepthMask open = 0;
  const Env *outer = nullptr;
  union {
    std::span<const TemplateArg> args = {};
    Class *cls;
    Frame *frame;
  };
  explicit Env(Kind kind = Args) : kind(kind) {}
};

// The parameters and local declarations of one instance of a function, by Symbol::slot. Those that are packs are a
// PackDecl. An element of an expansion statement has a Frame with what the statement declares, from `first_slot` on.
struct Frame {
  const FunctionTree *tree;
  Fn *function;
  std::span<Decl *> slots;
  uint32_t first_slot = 0;
  bool is_element = false;
  // For the parser, which is still in the function: Declarations::outlined makes what a name asks for.
  // is_hidden: it does not know them.
  bool is_outline = false, is_hidden = false;
  bool has(const Symbol &s) const { return s.slot - first_slot < slots.size(); }
  Decl *&operator[](const Symbol &s) { return slots[s.slot - first_slot]; }
};

//===----------------------------------------------------------------------===//
// Entities: those of HIR with their tree and Env
//===----------------------------------------------------------------------===//

struct Class : Record {
  ClassTree *tree = nullptr;
  const Env *env = nullptr;
  // The Env of its members: OfClass and then env.
  const Env *inner = nullptr;
  State bases_known = State::Unknown, completed = State::Unknown;
  // By Symbol::slot, made when something asks for them.
  std::span<Decl *> slots;
  // How many of ClassTree::specializations are declared.
  uint32_t num_specializations = 0;
  // The template that it is an instance of, or the pattern of.
  Tmpl *tmpl = nullptr;
  // A copy that only a deduction guide looks at, or the name of a lambda, whose errors are not reported: the class that
  // the guide makes, or itself.
  Class *made_by_guide = nullptr;
  // Of a template without arguments: its parameters stand for themselves, and type is a TemplateId or DependentName.
  bool is_open = false;
  // Its partial specialization is being chosen, and can name members of the class only if there is no end.
  bool is_choosing = false;
  // A class has it as a base, direct or not, that is not public.
  bool is_hidden_base = false;
  // It was in Unit::instances, or need not be: a deduction guide would make it.
  bool is_named_in = false;
  // What has no symbol: implicit members, and constructors that are inherited.
  ArenaList<Function *> implicit;
  // The same for templates of constructors that are inherited.
  ArenaList<Tmpl *> inherited_templates;
  bool inherits_default_constructor = false;
  // Sets of SpecialMember without the destructor. Plain: implicit, not deleted, and the same is true of all parts, so
  // that nothing needs to look at them. Waiting: not in `implicit` yet, see Classes::declareWaiting.
  uint8_t plain_members = 0, waiting_members = 0;
  // Functions, and templates of them, that friend declarations name: arguments of the class find them.
  ArenaList<Decl *> friend_functions;
  // A lambda in an expansion: the element that it is for, see Cx::pack_index.
  int32_t pack_index = -1;
};

inline bool isInOpenClass(const Function *f) { return f && f->parent && as<Class>(f->parent)->is_open; }

struct Fn : Function {
  // The first declaration; what a definition elsewhere says is in tree->definition.
  FunctionTree *tree = nullptr;
  const Env *env = nullptr;
  State typed = State::Unknown, checked = State::Unknown, exception_known = State::Unknown;
  // An explicit specialization or instantiation: its declaration may name what is private.
  bool ignores_access = false;
  // `params` is empty until Declarations::makeParameters, as most functions are only declared.
  bool has_no_variables = false;
  // Something names it that nothing may use, and it is in Unit::unchecked.
  bool is_noted = false;
  // It is only a declaration, whose default arguments no other scope knows.
  bool is_in_block = false;
  Frame *frame = nullptr;
  Tmpl *tmpl = nullptr;
  // The last declaration that says something about it already.
  const FunctionTree *merged = nullptr;
  // The return type as written when it contains a placeholder, before deduction replaces it.
  QualType declared_result;

  const Fn *primary() const { return as<Fn>(rare->primary); }
  // How many of the last parameters are sizes of objects, which callers do not write.
  unsigned numSizes() const { return tree && tree->type->function ? tree->type->function->num_sizes : 0; }
  const Fn &entity() const {
    const Fn *f = this;
    while (f->is_in_block)
      f = f->primary();
    return *f;
  }
};

struct Var : Variable {
  VariableTree *tree = nullptr;
  const Env *env = nullptr;
  State typed = State::Unknown, initialized = State::Unknown;
  bool ignores_access = false, is_noted = false;
  // It is in Emission::named_variables, or was.
  bool is_named = false;
  Tmpl *tmpl = nullptr;
  const VariableTree *merged = nullptr;
};

struct FieldDecl : Field {
  // Its initializer.
  bool is_evaluating = false, is_checked = false, has_error = false;
  VariableTree *tree = nullptr;
  // Of a lambda.
  const Variable *captured = nullptr;
  // The member for [*this] is const as *this was in a const lambda around it. Inside, *this is not const for that.
  bool is_const_copy = false;
};

struct EnumDecl : Enum {
  EnumTree *tree = nullptr;
  const Env *env = nullptr;
  State completed = State::Unknown;
  std::span<Decl *> slots;
};

struct Alias : Decl {
  static bool isKind(DeclKind k) { return k == DeclKind::Typedef; }
  TypedefTree *tree = nullptr;
  const Env *env = nullptr;
  State typed = State::Unknown;
};

// A using-declaration in an instance.
struct Import : UsingDecl {
  UsingTree *tree = nullptr;
  std::span<Decl *const> found;
  // For each of several functions a declaration that only names that.
  std::span<Decl *const> each;
};

struct Space : NamespaceDecl {
  Scope *names = nullptr;
};

struct ArgsKey {
  std::span<const TemplateArg> args;
  bool operator==(const ArgsKey &o) const { return std::equal(args.begin(), args.end(), o.args.begin(), o.args.end()); }
};
struct ArgsHash {
  size_t operator()(const ArgsKey &k) const { return hashOf(k.args); }
};

struct Tmpl : Template {
  TemplateTree *tree = nullptr;
  // Around the parameters.
  const Env *env = nullptr;
  // Its own parameters, and those around it that env leaves open, stand for themselves.
  const Env *own = nullptr;
  State typed = State::Unknown;
  // Those of TemplateTree::partials that are in `partials`.
  uint32_t num_partials = 0;
  // Null: the arguments do not fit.
  std::unordered_map<ArgsKey, Decl *, ArgsHash> instances;
  // Alias, concept: its value for some arguments.
  std::unordered_map<ArgsKey, TemplateArg, ArgsHash> values;
  ArenaList<Tmpl *> partials;
  // Its class with open parameters, for members of it that something names.
  front::Class *open_class = nullptr;
};

// Behind "use of 'A'".
constexpr const char *wrong_tag = " with tag type that does not match previous declaration";
constexpr const char *more_lax = "exception specification of overriding function is more lax than base version";
// The first declaration in the source, or null for what is implicit.
const DeclTree *treeOf(const Decl &d);

//===----------------------------------------------------------------------===//
// Contexts
//===----------------------------------------------------------------------===//

// What a message is about: a name or a type. An earlier error in one of them can be the reason for the message.
struct Subject {
  std::string_view name;
  QualType type;
  Subject(const Identifier *name) : name(name ? name->name : "") {}
  Subject(std::string_view name) : name(name) {}
  Subject(const std::string &name) : name(name) {}
  Subject(QualType type) : type(type) {}
};
using Subjects = std::initializer_list<Subject>;

// Where errors go. A quiet one is for what may fail: SFINAE, overload resolution, traits.
class Errors {
  Unit *const u;
  const bool is_quiet = true;
  // Unit::num_doubts at the beginning of the statement or declaration.
  unsigned num_doubts = 0;
  // An initializer that is written somewhere else than it is used.
  SourceLoc used_at = 0, written_at = 0;

public:
  // Something was reported here since it was made.
  bool has_failed = false;
  // Something failed without a message.
  bool is_silent = false;

  // `loc`, or where the default initializer is written that is analyzed for a use there.
  SourceLoc written(SourceLoc loc) const { return loc && loc == used_at ? written_at : loc; }

  explicit Errors(Unit *u) : u(u), is_quiet(false) {}
  // Quiet ones.
  explicit Errors(Unit &u) : u(&u) {}
  explicit Errors(const Errors *outer) : u(outer->u) {}
  Errors(const Errors &) = delete;
  bool isQuiet() const { return is_quiet; }
  void report(SourceLoc loc, std::string message);
  // An error that keeps nothing else from going on.
  void note(SourceLoc loc, std::string message);
  void unsupported(SourceLoc loc, std::string feature);
  // The reason for a failure was reported before: what follows from it is not.
  void silence();
  // What can only follow from an error that was reported before, if there was one.
  void follow(SourceLoc loc, std::string message);
  // What follows from an error in one of `about`. `is_lookup`: that one has no member of a name. That others in it
  // have errors is no reason for this.
  void follow(SourceLoc loc, std::string message, Subjects about, bool is_lookup = false);
  // Behind a declaration or statement with an error: whether to look for others.
  bool goOn();
  // At the beginning of a statement or declaration.
  void begin();
  // One in another.
  class Inner {
    Errors &errors;
    const unsigned old;

  public:
    explicit Inner(Errors &errors) : errors(errors), old(errors.num_doubts) { errors.begin(); }
    Inner(const Inner &) = delete;
    ~Inner() { errors.num_doubts = old; }
  };
  // Analyzes a default argument or a default member initializer: its errors are where it is written.
  class Default {
    Errors &errors;
    const SourceLoc used_at, written_at;

  public:
    Default(Errors &errors, SourceLoc used, SourceLoc written)
        : errors(errors), used_at(errors.used_at), written_at(errors.written_at) {
      errors.used_at = used, errors.written_at = written;
    }
    Default(const Default &) = delete;
    ~Default() { errors.used_at = used_at, errors.written_at = written_at; }
  };
};

// const, & and the like behind the parameters of a function. `ref_qualifier`: 1 is &, 2 is &&.
std::string qualifiersOf(unsigned quals, unsigned ref_qualifier);
std::string_view spellingOf(const Token &t);
// `base`: the token that the extent counts from.
std::string textOf(const Token *base, const Extent &e);

// The function, or the initializer of a variable, whose nodes are made. Only the statements and expressions in it
// change this, in the order of the source.
struct BodyState {
  Body &body;
  Fn *function = nullptr;
  // The body has the initializers of other variables, too.
  bool is_shared = false;
  // An instance left out a branch of "if constexpr".
  bool has_discarded = false;
  // The last expression of a statement expression, behind labels: its value is used.
  const ExprTree *last_value = nullptr;
  // See Body::scopes.
  uint32_t scope = 0;
  unsigned num_loops = 0;
  struct Switch {
    QualType type, condition_type;
    NodeId last_case, first_case;
    bool has_default;
    uint32_t region;
    // The last token.
    const Token *end;
  };
  OwnedVec<Switch> switches = {};
  // The innermost expansion statement around: the sizes of `switches` and `local_labels` in front of it.
  struct Expansion {
    size_t num_switches, num_labels;
  };
  const Expansion *expansion = nullptr;
  std::vector<std::pair<Identifier *, Label *>> labels = {}, local_labels = {};
  struct Region {
    uint32_t outer;
    // Something happens when it is left: a destructor or cleanup function runs, or a try block ends.
    bool has_exit;
  };
  OwnedVec<Region> regions = {};
  uint32_t region = 0;
  struct Jump {
    // Null: a computed goto, to every label whose address is taken.
    const Label *label;
    uint32_t region;
    SourceLoc loc;
  };
  OwnedVec<Jump> jumps = {};
  uint32_t num_labels = 0;
  // Temporaries in the expression that have to be destroyed.
  unsigned num_temporaries = 0;
  // One of them lives as long as the variable that the expression initializes.
  bool extends_destroyed = false;
  struct Returned {
    NodeId statement;
    uint32_t scope;
    const Variable *variable;
  };
  OwnedVec<Returned> returned = {};
  // The first scope in the innermost try block around: a throw moves only variables of it.
  uint32_t try_scope = 0;
  bool is_function_tried = false;
  bool is_in_handler = false;
  // A return statement in a coroutine was reported.
  bool has_wrong_return = false;
  // The type of the result with "auto" in it.
  QualType result_pattern = {};
  // Assignments to the sizes of variable arrays that the next declaration or expression needs.
  SmallVector<NodeId> pending_sizes = {};
  // Where the sizes, labels and jumps of an operand start.
  struct Mark {
    size_t num_sizes, num_labels, num_jumps;
  };
  Mark mark() const { return {pending_sizes.size(), labels.size(), jumps.size()}; }
  // C: the types that arrays have outside of the blocks that declare them with a bound.
  std::vector<std::pair<Var *, QualType>> outside_bounds = {};
  // In an instance: a variable has no type, and what is behind it in the block is not looked at.
  bool is_cut = false;
  uint64_t flexible_end = 0;
  // A lambda whose body this is: what it captures, and the body around it.
  struct Lambda {
    Class *record;
    BodyState *outer;
    const struct Cx *outer_cx;
    bool captures_by_copy = false, captures_by_reference = false;
    // Its body is only read to know what it captures: the parameters of a generic one are open.
    bool is_open = false;
    std::vector<Capture> captures = {};
    // The values of the captures, in the body around it.
    SmallVector<NodeId> inits = {};
  } *lambda = nullptr;
  // References in the expression to constants of an enclosing function whose value was not read yet.
  SmallVector<NodeId> named_constants = {};
};

// What the analysis of a tree depends on. It is passed down; whoever needs another one makes a copy and changes that.
// C: which bounds of arrays have to be constant. Folded: also those that only the compiler can evaluate.
enum class Bounds : uint8_t { Plain, Folded, OfParameter, Constant };

struct Cx {
  // Copied often: the pointers first, then what has 4 bytes, so that there are no holes.
  const Env *env = nullptr;
  BodyState *state = nullptr;
  Errors *errors = nullptr;
  // Token 0 of the extents, see DeclTree::base.
  const Token *base = nullptr;
  // Where members can be named by their access: the innermost class around, and the function.
  const Record *access_class = nullptr;
  const Function *access_function = nullptr;
  // The class that uses an alias template.
  const Record *alias_class = nullptr;
  // The type of "this" in a declaration, where there is no function.
  QualType this_type = {};
  // The operand of decltype.
  const ExprTree *decltype_operand = nullptr;
  // The parameter or field whose default argument or initializer is read.
  const Decl *default_of = nullptr;
  // Set if `initialized_object` is used.
  bool *uses_initialized_object = nullptr;
  // The base whose value is read; it may be abstract.
  const Record *initialized_base = nullptr;
  // The variable whose initializer is read.
  const Decl *initialized_variable = nullptr;
  // In the operand of typeid: where a member is named without an object, valid if it is not evaluated.
  SourceLoc *member_without_object = nullptr;
  // The class that a constructor copies an object of. If its argument needs such a copy first, there is no end.
  const Record *copied_class = nullptr;
  // Where the operator that is checked is looked up, if not only in the namespaces around the function.
  const NameTree *operators = nullptr;
  // The element of packs that names stand for, or -1.
  int32_t pack_index = -1;
  // A default argument or the initializer of a member is read: the place that uses it.
  SourceLoc default_loc = 0;
  // The object whose members get their default initializers: Opaque, or None.
  NodeId initialized_object = NodeId::None;
  // What Object stands for in the operand of offsetof.
  NodeId offsetof_object = NodeId::None;
  // How many instances led to this one.
  uint32_t instance_depth = 0;
  // Declarations with a larger Symbol::order are not visible, unless an instance is made.
  uint32_t order = ~0u;
  // In a defaulted comparison: `order` where it is used, up to which lookup by the types of arguments sees.
  uint32_t order_of_use = 0;
  Bounds bounds = Bounds::Plain;
  // The operand of sizeof, decltype and the like.
  bool is_unevaluated = false;
  // The value of `decltype_operand` is that of this expression: then a call may return an incomplete class.
  bool is_decltype_operand = false;
  // The statement of "if constexpr" that is not taken.
  bool is_discarded = false;
  // The first statement of "if consteval", or in a consteval function.
  bool is_immediate = false;
  // The operand of &, which names a member instead of using it.
  bool is_address_operand = false;
  // A user-defined conversion is in progress: the arguments of the constructor take no other one.
  bool is_nested_conversion = false;
  // The argument of a constructor that copies it in a direct initialization: explicit conversion functions count, too.
  bool is_copied_directly = false;
  // In a cast of C.
  bool ignores_base_access = false;
  // An implicit assignment copies a base: only its own part, and no virtual call.
  bool is_base_assignment = false;
  // An instance is made: names see everything that was declared so far.
  bool is_instance = false;
  // The parser asks what a name is, and the declaration that it is in checks the access; or none does. What has the
  // attribute unavailable may use everything.
  bool ignores_access = false;
  // `default_loc` is that of a default argument.
  bool is_default_argument = false;
  // The initializer of a capture. Outside of functions, lambdas in it have no name for other files.
  bool is_in_capture = false;
  // A name is only written down, for another file or to compare it, which completes no class.
  bool is_encoded = false;

  Body &body() const { return state->body; }
  Fn *function() const { return state->function; }
  Node &node(NodeId n) const { return state->body[n]; }
  QualType typeOf(NodeId n) const { return state->body[n].type; }
  SourceLoc locOf(NodeId n) const { return state->body[n].loc; }
  SourceLoc loc(const Extent &e) const { return base ? base[e.at].loc : 0; }
  // Of the type that the declaration `t` begins with, behind its qualifiers.
  SourceLoc locOfType(const TypeTree &t) const;
  bool failed() const { return errors->has_failed; }
  NodeId fail(SourceLoc loc, std::string message) const {
    errors->report(loc, std::move(message));
    return Bad;
  }
  NodeId follow(SourceLoc loc, std::string message) const { return errors->follow(loc, std::move(message)), Bad; }
  bool failTo(SourceLoc loc, std::string message) const { return errors->report(loc, std::move(message)), false; }
  bool followTo(SourceLoc loc, std::string message) const { return errors->follow(loc, std::move(message)), false; }
  NodeId follow(SourceLoc loc, std::string message, Subjects about, bool is_lookup = false) const {
    return errors->follow(loc, std::move(message), about, is_lookup), Bad;
  }
  bool followTo(SourceLoc loc, std::string message, Subjects about, bool is_lookup = false) const {
    return errors->follow(loc, std::move(message), about, is_lookup), false;
  }
  NodeId unsupported(SourceLoc loc, std::string feature) const {
    errors->unsupported(loc, std::move(feature));
    return Bad;
  }
  Cx unevaluated() const {
    Cx c = *this;
    c.is_unevaluated = true;
    return c;
  }
  Cx withPack(int32_t index) const {
    Cx c = *this;
    c.pack_index = index;
    return c;
  }
  Cx withOperators(const NameTree *n) const {
    Cx c = *this;
    c.operators = n;
    return c;
  }
};

// Something that may fail without an error. Unless it is kept, the nodes that it made are gone at the end.
class Attempt {
  BodyState *const state;
  uint32_t num_nodes = 0, num_lists = 0, num_inits = 0;
  unsigned num_temporaries = 0;
  bool is_kept = false;

public:
  Errors errors;
  Cx cx;
  explicit Attempt(const Cx &outer);
  Attempt(const Attempt &) = delete;
  ~Attempt();
  bool failed() const { return errors.has_failed; }
  // Returns whether nothing failed; then the nodes stay.
  bool keep() { return is_kept = !failed(); }
};

// Nodes that are read for their type or value only.
struct Scratch {
  Body body;
  BodyState state{body};
};

// The declarations that a name finds, the newest first. They are expressions of the kind OverloadSet until a call or a
// type chooses one: Node::b is the number in Unit::overloads, Node::a the object or None, extra: OverloadFlags.
struct Overloads {
  std::span<Decl *const> decls;
  bool has_args = false;
  std::span<const TemplateArg> args;
  // The class in which the name was looked up, for access.
  const Record *naming = nullptr;
  // For functions that the types of the arguments find; null after a scope.
  const NameTree *name = nullptr;
};

//===----------------------------------------------------------------------===//
// Parts
//===----------------------------------------------------------------------===//

// The parts have no state; Unit has the tables.
struct Part {
  Unit &u;
  explicit Part(Unit &u) : u(u) {}
};

// Lookup.cpp: from symbols to entities, and names that only an instance can look up
struct Lookup : Part {
  using Part::Part;
  using Found = SmallVector<Decl *>;
  // The Env that has the slots of the symbol: OfClass, OfFrame or Args; null if it is not templated or local.
  const Env *envOf(const Env *env, const Symbol &s);
  // What the symbol stands for in the Env, made if nobody has asked before; elements of packs as cx says. Null after an
  // error. `in`: the class that has it, if that is not one of the Env.
  Decl *entityOf(const Cx &cx, Symbol &s, Class *in = nullptr);
  Decl *memberAt(Class &c, Symbol &s);
  void defineFriends(Class &c);
  void completeWithoutMember(Class &c);
  // All declarations from the newest one on, without what is hidden: functions, templates of them, and what
  // using-declarations name; or one other entity.
  // Appends those that `out` does not have.
  static void addNew(Found &out, std::span<Decl *const> decls);
  void add(const Cx &cx, Symbol *newest, Class *in, Found &out, bool with_hidden = false);
  bool isType(const Cx &cx, const NameTree &n);
  // NameTree::local_class, if it has the name.
  Class *localClass(const Cx &cx, const NameTree &n);
  // Members of the class and its bases; with implicit ones. False for an error, not if there are none.
  bool findMembers(const Cx &cx, Class &c, const Identifier *id, Found &out, SourceLoc loc, Class **owner = nullptr);
  // Only of the class itself.
  void ownMembers(Class &c, const Identifier *id, Found &out);
  bool hasImplicit(const Class &c, const Identifier *id) const;
  void constructorsOf(Class &c, Found &out);
  static bool hasNoMembers(QualType scope);
  bool failScope(const Cx &cx, const NameTree &name, QualType scope);
  // Whatever the name finds. False after an error; nothing is one unless `may_be_missing`.
  bool find(const Cx &cx, const NameTree &name, Found &out, bool may_be_missing = false, Class **naming = nullptr);
  void byArguments(const Cx &cx, const NameTree &name, std::span<const NodeId> args, Found &out);
  void byArguments(const Cx &cx, const Identifier *id, std::span<const NodeId> args, Found &out);
  void byArguments(const Cx &cx, const Identifier *id, std::span<const NodeId> args, uint32_t order, Found &out);
  // In a namespace such as std, or null.
  Decl *inStd(std::string_view name);
  Identifier *special(std::string_view name);
  Identifier *const id_ctor = special("{ctor}"), *const id_assign = special("operator="),
                    *const id_conversion = special("operator type");

  // For Types::ofName
  // The symbol of the name has an entity in the Env, or it is the same everywhere.
  bool isBound(const Cx &cx, const NameTree &n);
  // The type before the last "::"; null for a namespace. False after an error.
  bool scopeType(const Cx &cx, const NameTree &n, QualType &type);
  // The class around the code that the type, which depends on parameters, is; or null.
  Class *openClassIn(const Cx &cx, QualType type);
  static bool hasOpenBase(const Class &c);
  // The class that a definition is of; that of a template or partial specialization is open.
  Class *classOfTree(const Cx &cx, const ClassTree &tree);
  // Of the namespace around.
  DeclScope *scopeOf(const Scope *s);
  // The type or template of types that the name stands for. Null if there is none or after an error.
  Decl *findType(const Cx &cx, const NameTree &n);
  // The one that `s` is a member of.
  Class *classOfMember(const Cx &cx, const Symbol &s, Class *in);
  // The class that has the name, and its symbol; that is null for an implicit member.
  struct Place {
    Class *owner = nullptr;
    Symbol *symbol = nullptr;
    // The last virtual base on the way to it.
    const Class *virtual_base = nullptr;
  };
  // Has no owner if there is none or after an error. `has_args`: instances of one template in several bases are the
  // template.
  Place placeOf(const Cx &cx, Class &c, const Identifier *id, bool is_type, SourceLoc loc, bool has_args = false);

private:
  bool selectConversions(const Cx &cx, const NameTree &n, Found &found);
  Decl *create(const Cx &cx, Symbol &s, const Env *env, DeclScope *scope);
  void search(Class &c, const Identifier *id, bool is_type, SmallVector<Place> &found,
              const Class *virtual_base = nullptr);
  void addImport(const Cx &cx, Symbol &s, Class *in, Found &out);
};

// Types.cpp: from trees to types
uint32_t parseMacOSVersion(std::string_view text);

struct Types : Part {
  using Part::Part;
  // Null after an error. Auto stays as it is.
  QualType of(const Cx &cx, const TypeTree &t);
  QualType ofName(const Cx &cx, const NameTree &n);
  const char *kindOf(const DeclTree &d) const;
  std::string tagError(const DeclTree *d, Tok key, bool has_args) const;
  // Of a declaration that names a type, or null.
  QualType ofDecl(const Cx &cx, Decl *d);
  // The class that a type is or, if it depends on parameters, that of its template; or null.
  Class *classOf(QualType t);
  QualType adjustParameter(QualType t);
  // WrittenTypes.cpp: tells TranslationUnit::written how `d` writes its type, or that of a function.
  void noteWritten(const Cx &cx, const Decl &d, const TypeTree &t, QualType type);
  const WrittenType *written(const Cx &cx, const TypeTree &t, QualType type);
  // Whether `only`, the only parameter and without a name, is that of f(V), where V stands for void.
  static bool meansNoParameters(const ParamTree &only, QualType type);
  // What attributes make of the type itself: mode, vector_size, aligned.
  QualType withAttributes(const Cx &cx, QualType t, AttributeTrees attributes, Attributes &a);
  void attributesOf(const Cx &cx, AttributeTrees attributes, Attributes &a);
  // `place`: a set of AttributePlaces.
  bool checkPlaces(const Cx &cx, AttributeTrees attributes, uint32_t place);
  // Only those that say something of the name of a class or template, whose parameters are not known here.
  void tagsOf(const Cx &cx, AttributeTrees attributes, Attributes &a);
  QualType withNoReturn(QualType f);
  QualType applyAttributes(const Cx &cx, QualType type, Attributes &a, SourceLoc loc);
  // C: "_Alignas" can not ask for less than the type has.
  bool checkAlignas(const Cx &cx, const Attributes &a, QualType type);
  bool checkAlignas(const Cx &cx, const VariableTree &t, QualType type);
  bool checkLocalVLA(const Cx &cx, QualType type, SourceLoc loc);
  QualType failDeduced(const Cx &cx, QualType type, SourceLoc loc, const char *place);
  // The parameters are put into the frame. `is_declaration`: of the function of the frame; `params` stays empty if
  // Declarations::makeParameters can make them later.
  QualType ofFunction(const Cx &cx, const TypeTree &t, Frame &frame, bool is_declaration,
                      std::vector<Variable *> &params, std::vector<PackDecl *> &packs);

  Var *parameter(const Cx &cx, const ParamTree &p, QualType type, uint32_t index);

private:
  QualType make(const Cx &cx, const TypeTree &t);
  QualType arrayOf(const Cx &cx, const TypeTree &t, bool is_parameter = false);
  bool checkElement(const Cx &cx, QualType element, SourceLoc loc);
  bool parameters(const Cx &cx, const FunctionTypeTree &f, Frame &frame, bool may_wait, std::vector<Variable *> &params,
                  std::vector<PackDecl *> &packs, SmallVectorImpl<QualType> &types);
  void alignmentOf(const Cx &cx, const AttributeTree &t, Attributes &a);
  void attributeOf(const Cx &cx, const AttributeTree &t, Attributes &a);
  void enableIf(const Cx &cx, const AttributeTree &t, Attributes &a);
};

// What auto is in the first declarator of a declaration.
struct DeducedAuto {
  QualType type;
  const Identifier *name = nullptr;
};

// Declarations.cpp: entities, and the queries for what is known of them
struct Declarations : Part {
  using Part::Part;
  std::string underlyingError(QualType given, QualType old);
  // Of a declaration in an Env; `scope`: what it is a member of. Not yet typed.
  Decl *create(const Cx &cx, DeclTree &t, const Env *env, DeclScope *scope);
  // The parser has read a declaration at namespace scope that is not templated.
  void declare(DeclTree &t);
  bool completeBases(Class &c);
  // The variables of the parameters, which the type does not need. Bodies, default arguments and names do.
  void makeParameters(Fn &f);
  // Lets `cx` see the variables around the parser in `t`. False if a local class is in the way.
  bool enterOutline(Cx &cx, const FunctionTree &t);
  // Sets `slot` to a local variable or typedef with its type, and a value if it is constant. Not what has an address
  // that types can name, nor what declares classes: the analysis makes others.
  void outlined(const Cx &cx, Symbol &s, Decl *&slot);
  // Whether the class is complete now.
  bool complete(Class &c);
  // For what needs the class later, but not to know its own type.
  void completeUnlessTyping(Class &c);
  bool complete(EnumDecl &e);
  // C23.
  bool isSameTag(QualType a, QualType b, bool is_anonymous);
  // The type and the parameters. A deduced result needs result().
  bool typed(Fn &f);
  bool typed(Var &v);
  bool typed(Alias &a);
  bool typed(Tmpl &t);
  // Makes the body; also of an implicit function. False if there is no definition or an error in it.
  // `is_pattern`: only for its errors, the parameters of the templates around it stand for themselves.
  bool checkBody(Fn &f, bool is_pattern = false);
  // At the end of the file: looks for errors in the body and the initializers of something in Unit::unchecked.
  void checkUnused(Decl &d);
  // Looks for errors in the body that no arguments of the templates around it can avoid.
  void checkPattern(FunctionTree &t);
  void checkPattern(ClassTree &t);
  // The type of the result is known: reads the body if it is "auto".
  bool result(Fn &f, const Cx &cx, SourceLoc loc);
  // For the parser. False if they name different types, which no arguments change.
  bool nameSameType(Symbol &a, Symbol &b);
  // Whether the typedef agrees with others of the name in its scope.
  bool checkTypedef(const Cx &cx, Alias &a);
  bool isNoexcept(const Function &f);
  // The type, to which the value of noexcept(...) belongs since C++17.
  QualType typeOf(const Function &f);
  // Reads the initializer.
  bool initialize(Var &v);
  NodeId defaultArgument(const Cx &cx, Fn &f, size_t param, SourceLoc loc);
  // Those of a function in a block that name what the block has may be wrong even if no call needs them.
  bool checkDefaultArguments(const Cx &cx, Fn &f);
  NodeId fieldInitializer(const Cx &cx, FieldDecl &f, SourceLoc loc);
  // For a body of `f` or a declaration of it.
  Cx contextOf(const Fn &f, BodyState &s, Errors &errors);
  Cx contextOf(const Class &c, BodyState &s, Errors &errors);
  bool isSame(Tmpl &a, Tmpl &b);
  // Whether they have the same constraints behind their parameters.
  bool isSameClause(Fn &a, Fn &b);
  bool isSameFunction(const FunctionTree &a, const Env *a_env, const FunctionTree &b, const Env *b_env);
  // `t`, or the tree of `later`: a later declaration of `f`. Both say the same about exceptions.
  bool checkExceptions(const Cx &cx, const Fn &f, const FunctionTree &t);
  bool checkExceptions(const Fn &f, const Fn &later, Errors &errors);
  bool hasSameResult(const Decl &old, const Decl &d);
  // For the parser: the symbol in the scope that `later`, a function or a template of one, declares again; or null.
  Symbol *previous(const Scope &in, DeclTree &later);
  // Reads the declarations that have been added since the last time. False after an error.
  bool update(Fn &f);
  bool update(Var &v);
  void emit(Fn &f);
  void emit(Var &v);
  // Those in the class.
  void declareSpecializations(Class &c);
  void readInstantiation(Entity &e, const DeclTree *tree);
  // Of an explicit specialization, declared with `trees`; `own` is that declaration alone.
  bool specializeAttributes(const Cx &cx, Entity &to, const Entity &own, AttributeTrees trees, SourceLoc loc);

private:
  // Of the declaration whose variables initialize() has read last.
  DeducedAuto deduced;
  std::pair<const Specifiers *, const Env *> deduced_in;

  Cx contextOf(const Fn &f, const FunctionTree *tree, const Env *env, Frame *frame, BodyState &s, Errors &errors);
  Decl *createExternal(const Cx &cx, DeclTree &t);
  Decl *findUnseen(Decl &e);
  bool mayWait(const DeclTree &t) const;
  bool merge(Fn &f, const FunctionTree &t, const Env *env, Errors &errors);
  bool merge(Var &v, const VariableTree &t, Errors &errors);
  bool addDefinition(Fn &f, const FunctionTree &t, const Env *env);
  bool isSame(Fn &a, Fn &b);
  bool addFriend(const Cx &cx, Class &c, const FriendTree &t, SmallVector<const Decl *> &friends);
  Frame *frameFor(Fn &f, const FunctionTree &t);
  void nameParameters(Fn &f, const FunctionTree &t);
  void define(Fn &f, const FunctionTree &t);
  void noteInline(Fn &f);
  void define(Var &v, const VariableTree &t);
  void specialize(const Cx &cx, TemplateTree &tree, DeclScope *scope);
  // C: one more declaration of an entity that is known.
  bool mergeType(Fn &f, const FunctionTree &t, const Env *env, Errors &errors);
  bool mergeType(Var &v, const VariableTree &t, const Env *env, Errors &errors);
  QualType typeInC(const Cx &cx, const FunctionTree &t, Frame &frame, std::vector<Variable *> &params);
  // Puts the parameters of the definition into the frame.
  bool parametersInC(const Cx &cx, Fn &f, const FunctionTree &t, Frame &frame);
  // C: what a block declares is the function or variable of the file.
  Decl *createExternalC(const Cx &cx, DeclTree &t);
  // C: a name for the assembler has to come before the first use and agree with others.
  void checkAsmName(const Cx &cx, const Entity &e, const Attributes &a, SourceLoc loc);
  bool completeC(const Cx &cx, EnumDecl &e, const EnumTree &t, const Attributes &attrs);
  void noteUnavailable(const Cx &cx, const EnumConstant &c, const EnumDecl &e, const EnumeratorTree &t);
  // C23. The types of members have to be the same, not only compatible.
  bool isSameInC(QualType a, QualType b);
  bool checkRepeated(const Cx &cx, const Decl &d, Symbol *first);
  void defineC(Fn &f, const FunctionTree &t);
  void defineC(Var &v, const VariableTree &t);
  void declareAnonymousUnion(const Cx &cx, VariableTree &t, DeclScope *scope);

  // DeclarationChecks.cpp
  bool checkFunction(const Cx &cx, const Fn &f);
  // What the arguments of a function template decide.
  bool checkInstance(const Cx &cx, const Fn &f);
  bool checkUsing(const Cx &cx, Class &c, const UsingTree &t, QualType type);
  bool checkUsingInInstance(const Cx &cx, Class &c, const UsingTree &t);
  bool checkFriendParams(const Cx &cx, const FriendTree &t);
  bool checkOverload(const Cx &cx, Class &c, Fn &f, const Symbol &s);
  bool checkDefaulted(const Cx &cx, Fn &f);
  bool checkStaticMember(const Cx &cx, const Var &v);
  bool checkConstexpr(const Cx &cx, const Fn &f, const FunctionTree &t);
  bool checkSameResult(const Cx &cx, const Decl &old, const Decl &d);

public:
  static bool sameParams(QualType a, QualType b);
  // The instance `c` and those of its members that nothing names, for their errors.
  bool checkInstance(Class &c);
};

// Templates.cpp: arguments and instances
struct Templates : Part {
  using Part::Part;
  Tmpl &templateOf(const Decl &d) { return const_cast<Tmpl &>(as<Tmpl>(d)); }
  const Env *bind(const Env *outer, uint32_t depth, std::span<const TemplateArg> args);
  const Env *open(const Env *outer, uint32_t depth);
  // Of a declaration in an Env. Not yet typed.
  Tmpl &templateFor(const Cx &cx, TemplateTree &tree, const Env *env, DeclScope *scope);
  // The parameters, the arguments of a partial specialization and the signature of a function: for Declarations::typed.
  bool typed(Tmpl &t);
  // __make_integer_seq and its like.
  void addBuiltinTemplates();
  // The list of the parameters.
  static uint32_t depthOf(const Tmpl &t) { return t.tree ? t.tree->depth : 0; }
  // For trees of the template. False if there are too many instances in each other.
  bool enter(const Cx &cx, const Tmpl &t, const Env *env, Cx &out);
  // With the parameters standing for themselves; the constraints of a function can name its parameters.
  bool enterPattern(const Tmpl &t, BodyState &state, Errors &errors, Cx &out);
  // The template with the body, or null.
  TemplateTree *definitionOf(const Tmpl &t);
  static Class *classAround(const DeclScope *s);
  // How many instances needed the one that `s` is in.
  static uint32_t depthIn(const DeclScope *s);
  // The parameters as arguments for a type: packs are expansions.
  ArgList ownArgs(const Tmpl &t);
  // The function of a template whose parameters follow `params` in one list. Null after an error.
  Fn *flatFunction(const Cx &cx, Tmpl &t, std::vector<TemplateParam> &params, std::span<const TemplateArg> known = {});
  // The parameter in the declaration that has its default argument, or null.
  static const TemplateParamTree *defaultOf(const Tmpl &t, size_t param);
  bool hasDefault(const Tmpl &t, size_t param);

  // What the packs in a pattern have. Open: some stand for themselves.
  struct PackShape {
    bool is_open = false, has_known = false;
    // Of each element: it is itself an expansion.
    std::vector<bool> expansions = {};
  };
  // False after an error: there is no pack, or they have different lengths.
  bool shapeOf(const Cx &cx, const ArgTree &pattern, PackShape &s, SourceLoc loc);
  // What a parameter stands for, of a pack the element that cx says. False if there is none.
  bool argOfParam(const Cx &cx, const Symbol &s, TemplateArg &a);
  // The parameter of the list as an argument. `level`: how many open lists are around it.
  TemplateArg dependentArg(const TemplateParam &p, unsigned level, unsigned index);
  // The parameters that have `args`, for a list in `outer`.
  std::span<const TemplateArg> openArgs(std::span<const TemplateArg> args, const Env *outer);
  // `env` in terms of the parameters of the templates around it: C<N> is not C<M> in A<0, 0>.
  const Env *inPattern(const Env *env);
  // T::template U.
  Tmpl &dependentTemplate(QualType name);
  TemplateArg packOf(std::span<const TemplateArg> elements);
  Decl *declarationOf(Identifier *name, const TemplateArg &a);

  // The arguments as they are written; packs are expanded. `t`: the template that they are for, if that is known.
  // The argument with the value of an expression.
  bool valueArg(const Cx &cx, NodeId e, const TemplateParam *p, TemplateArg &a, SourceLoc loc);
  bool argsOf(const Cx &cx, std::span<const ArgTree> args, ArgList &out, Tmpl *t = nullptr);
  // Adds the default arguments of a template template parameter, and makes those for its pack one if `t` is a
  // parameter.
  bool completeForParam(const Cx &cx, const Symbol &param, const Tmpl &t, ArgList &args);
  bool convertArgument(const Cx &cx, const TemplateParam &p, QualType type, TemplateArg &a);
  bool isStructural(QualType type);
  // The type of a parameter that is a value.
  bool checkValueParam(const Cx &cx, QualType type, SourceLoc loc);
  // Converts them to the parameters and adds defaults; packs are one argument.
  bool complete(const Cx &cx, Tmpl &t, std::span<const TemplateArg> given, ArgList &out,
                SourceLoc loc);
  // A class, what an alias stands for, or a type that depends on parameters.
  QualType typeOf(const Cx &cx, Tmpl &t, std::span<const TemplateArg> given, SourceLoc loc);
  Class *classOf(const Cx &outer, Tmpl &t, std::span<const TemplateArg> args, SourceLoc loc);
  Class &openClass(Tmpl &t);
  Fn *functionOf(const Cx &cx, Tmpl &t, std::span<const TemplateArg> args, SourceLoc loc);
  // The declaration with arguments that can depend on the parameters of another template, to compare the two. It is no
  // instance that others find. Null if there is none.
  Fn *patternWith(Tmpl &t, std::span<const TemplateArg> args);
  Var *variableOf(const Cx &cx, Tmpl &t, std::span<const TemplateArg> args, SourceLoc loc);
  bool isSatisfied(const Cx &cx, Tmpl &t, std::span<const TemplateArg> args, SourceLoc loc);
  NodeId valueOf(const Cx &cx, const TemplateArg &a, SourceLoc loc);
  bool checkOuterParams(const Cx &cx, TemplateParamTrees params);
  // Whether e, of the type or converted to it, can be an argument.
  bool argumentOf(const Cx &cx, NodeId e, QualType type, TemplateArg &a);
  // The definition that an instance uses, and its arguments.
  static constexpr uint32_t max_depth = 1024;
  bool failDepth(Errors &errors, SourceLoc loc);
  // Before the type of a member of an instance: it can need the same member of the next one.
  bool checkDepth(const Cx &cx, SourceLoc loc);
  Tmpl *choosePattern(Tmpl &t, std::span<const TemplateArg> args, uint32_t depth,
                      ArgList &pattern_args, SourceLoc loc, const Record *self = nullptr);
  // The class gets the tree and Env of its definition, unless that was done. False after an error.
  bool chooseDefinition(Class &c);
  // The primary template as a class with these arguments, which can have a specialization: for its constructors.
  Class &patternClass(Tmpl &t, const Env *env, QualType type);
  QualType initializerListOf(const Cx &cx, QualType element, SourceLoc loc);

  // template <> for an instance or a member of one. Null after an error.
  bool enterOwner(const Cx &cx, const FunctionTree &f, const Env *&env, DeclScope *&scope);
  bool explicitArgs(const Cx &cx, std::span<Decl *const> found, std::span<const ArgTree> trees,
                    ArgList &out);
  bool expandArgs(const Cx &cx, Tmpl &t, std::span<const TemplateArg> &args, ArgList &own);
  Decl *declareSpecialization(const Cx &cx, TemplateTree &tree, DeclScope *scope);
  // A member template of an instance.
  void specializeMember(const Cx &cx, TemplateTree &tree);
  // What an attribute of the declaration says, or 0.
  uint8_t visibilityIn(const Cx &cx, const DeclTree &d);
  // `is_explicit`: the attributes are those of an explicit instantiation or specialization.
  void setVisibility(Class &c, const Attributes &attrs, bool is_explicit);
  bool instantiate(const Cx &cx, InstantiationTree &tree);
  bool checkAgain(const Cx &cx, const Instance *i, const std::string &name, bool is_extern, SourceLoc loc);
  // The declaration of the function that has its body, or null, and the Env of that.
  struct Definition {
    FunctionTree *tree = nullptr;
    const Env *env = nullptr;
  };
  Definition definitionOf(const Fn &f);
  // `visibility`: that of its attribute, or 0.
  void noteExplicitInstantiation(Entity &e, bool is_extern, uint8_t visibility = 0);
  static bool defines(const VariableTree &t, const Var &v);
  bool checkInstantiated();
  // "extern template" can name a class around the function or variable.
  void noteOtherFile(Entity &e);
  bool instantiateMembers(Class &c);
  // A using-declaration names constructors of a base.
  Tmpl &inheritTemplate(Class &c, Tmpl &from);
  void setTree(Class &c, ClassTree &tree, const Env *env);
  void addPartials(Tmpl &t);
  void addPartial(Tmpl &t, TemplateTree &tree);
  // The first declaration that is no friend of a class template.
  void replaceTree(Tmpl &t, TemplateTree &tree);
  // For the parser: the partial specialization of the class template with these parameters and arguments, its
  // definition if there is one, or null.
  TemplateTree *findPartial(Symbol &primary, Class *in, TemplateParamTrees params, ExprTree *requires_clause,
                            std::span<const ArgTree> args);

  // Constraints.cpp
  // Null after an error, else the value of the constraint.
  std::optional<bool> holds(const Cx &cx, const ExprTree &e);
  // `self`: the class that a partial specialization is for.
  bool satisfiesParams(const Cx &cx, Tmpl &t, std::span<const TemplateArg> args, const Record *self = nullptr);
  // The constraints of single parameters. `names_params`: only those that name parameters of the function.
  bool satisfiesEach(const Cx &inner, const Tmpl &t, std::span<const TemplateArg> args, bool names_params);
  NodeId requires_(const Cx &cx, const RequiresTree &tree, SourceLoc loc);
  // `c` sees the parameters of a requires-expression. False after an error.
  bool enterRequires(const Cx &cx, const RequiresTree &tree, SourceLoc loc, Cx &c, std::vector<const Var *> &params);
  // The concept in front of a parameter, also in "C auto N", or null.
  static const NameTree *constraintOf(const TemplateParamTree &p);
  // The one behind the parameters of a function, or null.
  static const ExprTree *clauseOf(const Function &f);
  // The template that a constraint names, and its arguments, which are added. `allows_invalid`: as
  // TemplateArg::Invalid.
  Tmpl *conceptOf(const Cx &cx, const NameTree &name, ArgList &args, bool allows_invalid = false);
  Tmpl *conceptOf(const Cx &cx, const NameTree &name);
  // Whether two declarations demand the same; null stands for nothing.
  bool isSameConstraint(const Cx &a_cx, const ExprTree *a, const Cx &b_cx, const ExprTree *b);
  bool isSameNoexcept(const Cx &a_cx, const FunctionTree &a, const Cx &b_cx, const FunctionTree &b);
  static bool isSameParam(const TemplateParam &a, const TemplateParam &b);
  bool isSameParams(Tmpl &a, Tmpl &b);
  static DepthMask maskOfConstraints(const TemplateTree *tt, const FunctionTree &f);
  // The message about another number of parameters or other kinds of them. `at`: the first token of `later`, set to the
  // one that it is about. Empty: they are the same.
  std::string differenceOf(TemplateParamTrees old, TemplateParamTrees later, const Token *&at, bool is_inner = false);
  // The message about the first difference of `later` to the template `s`, whose parameters have the same kinds, and
  // which token that is about. Empty: they are the same.
  // `env`: of `later`, if it is a friend.
  std::string differenceOf(Symbol &s, TemplateTree &later, const Token *&at, const Env *env = nullptr);
  static bool hasConstraints(const TemplateTree &t);
  // `t`: a member template of an instance, whose arguments can make its declaration wrong.
  bool checkMember(Tmpl &t);

  QualType typeOfValueParam(const Cx &cx, const Tmpl &t, size_t param, std::span<const TemplateArg> args,
                            int32_t element = -1);
  // Whether the pack of a template that is an argument stands for a parameter that is none: template <class...> for
  // template <class> class. As in clang, what needs this is worse than what does not.
  static bool usesPackForOne(std::span<const TemplateParam> params, std::span<const TemplateArg> args);
  // Whether the template `a` can be the argument for the parameter `p` of `t`.
  bool checkTemplateArgument(const Cx &cx, const Tmpl &t, const TemplateParam &p, Tmpl &a, SourceLoc loc);

private:
  bool addParams(const Cx &cx, TemplateParamTrees trees, Env &own, unsigned level, unsigned first,
                 std::vector<TemplateParam> &out);
  Tmpl &paramTemplate(uint64_t index, Identifier *name);
  bool argOf(const Cx &cx, const ArgTree &tree, const TemplateParam *p, TemplateArg &a);
  bool valueArg(const Cx &cx, const ExprTree &tree, const TemplateParam *p, TemplateArg &a);
  bool objectArgument(const Cx &cx, NodeId e, TemplateArg &a);
  bool defaultArg(const Cx &cx, const Tmpl &t, size_t param, QualType type, std::span<const TemplateArg> before,
                  TemplateArg &a);
  QualType typeOfBuiltinTemplate(const Cx &cx, const Tmpl &t, std::span<const TemplateArg> args, SourceLoc loc);
  // What std::common_type has for the types, or null. `base`: std::common_type_t, for which there are specializations.
  QualType commonType(const Cx &cx, Tmpl &base, std::span<const TemplateArg> types, SourceLoc loc);
  Instance *createInstance(const Cx &cx, const Tmpl *from, std::span<const TemplateArg> args);
  // `outer`: whoever needs it.
  Fn *declareInstance(const Cx &cx, Tmpl &t, const Env *env, const Cx &outer);
  Fn *findSpecialized(const Cx &cx, const NameTree *name, Symbol *primary, Fn &wanted, SourceLoc loc);
};

// Deduction.cpp
struct Deductions : Part {
  using Part::Part;
  // CWG1391: an argument that does not fit a parameter without template parameters comes before errors in the others.
  // `needs_class`: set instead of trying the conversions of classes.
  bool fitsPlainParams(const Cx &cx, const Function &f, std::span<const NodeId> args, bool *needs_class = nullptr);
  Fn *call(const Cx &cx, Tmpl &t, std::span<const TemplateArg> explicit_args, NodeId object,
           std::span<const NodeId> args);
  Fn *fromType(const Cx &cx, Tmpl &t, std::span<const TemplateArg> explicit_args, QualType type,
               bool is_declaration = false);
  Fn *conversion(const Cx &cx, Tmpl &t, NodeId object, QualType type);
  Fn *specialize(const Cx &cx, Tmpl &t, std::span<const TemplateArg> explicit_args);
  // `depth`: that of the instance. `self`: the class, which can be a friend of one in its arguments.
  bool pattern(Tmpl &partial, std::span<const TemplateArg> args, ArgList &out, uint32_t depth = 0,
               const Record *self = nullptr);
  // The types of the parameters of `f` that count beside `g`. `num_args`: of the call, with the object.
  std::vector<QualType> comparedParams(const Function &f, const Function &g, size_t num_args = ~size_t(0));
  bool isMoreSpecialized(Tmpl &a, Tmpl &b, bool is_reversed = false, size_t num_args = ~size_t(0));
  bool isMoreSpecializedPattern(Tmpl &a, Tmpl &b);
  bool isMoreSpecializedThanPrimary(Tmpl &primary, Tmpl &partial);
  bool checkValues(Tmpl &primary, Tmpl &partial);
  bool checkPartial(Tmpl &primary, Tmpl &partial);
  int compareConstraints(const Function &a, const Function &b);
  // 1 if `a` demands what `b` does and more, -1 for the opposite, otherwise 0.
  int compareTemplateConstraints(Tmpl &a, Tmpl &b);
  // Whether `given` as the argument demands nothing that the parameter does not. `own`: of the parameter's own list.
  bool isAtLeastAsConstrained(const TemplateParamTree &parameter, const Env *own, Tmpl &given);
  bool satisfiesConstraints(const Function &f);
  QualType deduceClass(const Cx &cx, Tmpl &t, std::span<const NodeId> args, bool is_list, InitKind kind, SourceLoc loc);
  // Structured bindings: how many elements std::tuple_size gives the type, or -1 if it is no tuple. Null after an
  // error.
  std::optional<int64_t> tupleSize(const Cx &cx, QualType type, SourceLoc loc);
  // The value that get gives for one of them, and its type. Bad after an error.
  NodeId tupleElement(const Cx &cx, const Var &object, uint64_t index, QualType &element, SourceLoc loc);

private:
  void addGuides(const Cx &cx, Tmpl &t);
};

// Encoding.cpp: expressions that depend on parameters, in types and names
struct Encoding : Part {
  using Part::Part;
  // Equal expressions give the same argument.
  TemplateArg of(const Cx &cx, const ExprTree &e);
  // decltype(e), __remove_cv(T) and the like.
  QualType typeOf(const Cx &cx, const TypeTree &t);
  // Another one for each place and arguments: for what has no encoding.
  TemplateArg unknown(const Cx &cx, const Extent &extent, DepthMask mask);
  void constraintsOf(const Entity &e);
  void encodeConstraints(Fn &f, Tmpl *t);
  // A declaration where the parameters of all templates around stand for themselves.
  struct OpenFunction {
    // Null after an error.
    Fn *function = nullptr;
    // What it is the pattern of, or null.
    Tmpl *tmpl = nullptr;
    // The class that it is in or a friend of, or null.
    Class *around = nullptr;
    bool is_friend = false;
  };
  // `f`: of the template `t` if that is not null.
  OpenFunction openOf(Fn &f, Tmpl *t);

private:
  // The class in which the parameters of all templates around stand for themselves; null if there are none.
  Class *openOf(Class &c);
  Class *openClosure(const Class &c);
  const Env *openOf(const Env *env);
};

// Expressions.cpp, Primary.cpp: from trees to nodes
struct Expressions : Part {
  using Part::Part;
  // Whether the value or type depends on parameters that the Env leaves open.
  static bool isDependent(const Cx &cx, DepthMask mask) { return ((cx.env ? cx.env->open : 0) | HasError) & mask; }
  // Bad after an error. Names of functions are an OverloadSet, lists a BracedList.
  NodeId check(const Cx &cx, const ExprTree &e);
  // Those that do not depend on open parameters, of an expression that does. False after an error.
  bool checkOperands(const Cx &cx, const ExprTree &e);
  // Elements of expansions are several.
  bool checkList(const Cx &cx, std::span<ExprTree *const> list, SmallVector<NodeId> &out);
  // Calls `fn` with a Cx for each element of the packs in the tree, until it returns false. False after an error.
  template <class Tree, class F> bool expand(const Cx &cx, const Tree &t, F fn, bool from_last = false);
  // An integer constant expression.
  bool constant(const Cx &cx, const ExprTree &e, __int128 &value, const char *what, bool may_fold = false);
  std::optional<bool> condition(const Cx &cx, const ExprTree &e, const char *what, bool is_converted = false);
  std::optional<bool> noexceptValue(const Cx &cx, const ExprTree &e);
  std::optional<bool> explicitValue(const Cx &cx, const ExprTree &e);
  // Whether `e` can be a converted constant of type bool.
  bool checkConvertedBool(const Cx &cx, NodeId e, SourceLoc loc, const char *what);
  // Null after an error.
  // Makes `cx` that for the element pack...[index].
  bool enterElement(Cx &cx, const NameTree &pack, const ExprTree &index, SourceLoc loc);
  QualType typeOf(const Cx &cx, const ExprTree &e, bool as_decltype);
  // The value of an object of the type from its initializer, or None if it stays uninitialized. Sets a type with auto,
  // of a class without its arguments, or of an array without a bound. `declared`: as for Initialization::deduceAuto.
  NodeId initializer(const Cx &cx, QualType &type, InitStyle style, std::span<ExprTree *const> init, SourceLoc loc,
                     const TypeTree *declared = nullptr);

  // CExpressions.cpp
  // The expression behind the assignments to the sizes that its types need, from `first` on.
  NodeId withSizes(const Cx &cx, NodeId e, size_t first);

  // Primary.cpp
  // Of a number: what is behind the digits as an operator for literals sees it.
  static std::string_view suffixOf(std::string_view number);
  // The characters of a string literal.
  bool text(const Cx &cx, const ExprTree &e, std::string &out);

private:
  static ArgTree patternOf(const ExprTree &e) { return {.value = const_cast<ExprTree *>(&e)}; }
  static ArgTree patternOf(const TypeTree &t) { return {.type = const_cast<TypeTree *>(&t)}; }
  static ArgTree patternOf(const NameTree &n) { return {.tmpl = const_cast<NameTree *>(&n)}; }
  NodeId combine(const Cx &cx, Tok op, NodeId a, NodeId b, SourceLoc loc);
  NodeId binary(const Cx &cx, const ExprTree &e);
  NodeId fold(const Cx &cx, const ExprTree &e, SourceLoc loc);
  NodeId query(const Cx &cx, const ExprTree &e, SourceLoc loc);
  // The type of the operand `e` of sizeof or typeof, which gave `n` and is variable. If the operand does something, it
  // is checked again and evaluated with the sizes that are pending. Null after an error.
  QualType evaluateOperand(const Cx &cx, const ExprTree &e, NodeId n, const BodyState::Mark &start);
  NodeId allocation(const Cx &cx, const Allocation &a, SourceLoc loc);
  NodeId trait(const Cx &cx, const ExprTree &e, SourceLoc loc);
  NodeId generic(const Cx &cx, const ExprTree &e, SourceLoc loc);

  // CExpressions.cpp
  NodeId checkInC(const Cx &cx, const ExprTree &e, SourceLoc loc);
  NodeId nameInC(const Cx &cx, NameTree &n, SourceLoc loc, bool is_callee);
  NodeId increment(const Cx &cx, Tok op, NodeId e, SourceLoc loc, bool is_postfix);
  NodeId combineInC(const Cx &cx, Tok op, NodeId a, NodeId b, SourceLoc loc);
  NodeId offsetInC(const Cx &cx, const ExprTree &e, QualType &type, SourceLoc loc);
  // Gives an array its size. `is_exact`: of a constexpr variable.
  NodeId initializerInC(const Cx &cx, QualType &type, const ExprTree &e, SourceLoc loc, bool is_exact);
  NodeId compoundLiteral(const Cx &cx, const ExprTree &e, SourceLoc loc);

  // Primary.cpp
  NodeId number(const Cx &cx, const ExprTree &e, SourceLoc loc);
  NodeId character(const Cx &cx, const ExprTree &e, SourceLoc loc);
  bool decode(const Cx &cx, const ExprTree &e, TextLiteral &literal);
  NodeId string(const Cx &cx, const ExprTree &e, SourceLoc loc);
  // The operators for the suffix, which ExprTree::name names. False after an error.
  bool literalOperators(const Cx &cx, const ExprTree &e, SmallVector<Decl *> &found);
  NodeId literalOperator(const Cx &cx, const ExprTree &e, std::string_view suffix, std::span<const NodeId> args,
                         SourceLoc loc);
  NodeId literalOperatorOfNumber(const Cx &cx, const ExprTree &e, const std::string &source, SourceLoc loc);
  NodeId functionName(const Cx &cx, const ExprTree &e, SourceLoc loc);
  NodeId offsetOf(const Cx &cx, const ExprTree &e, SourceLoc loc);
  bool offsetIn(const Cx &cx, NodeId object, int64_t &offset);
  NodeId argumentOfVAList(const Cx &cx, const ExprTree &e, SourceLoc loc);
  NodeId builtinCast(const Cx &cx, const ExprTree &e, SourceLoc loc);
};

// Statements.cpp
struct Statements : Part {
  using Part::Part;
  NodeId check(const Cx &cx, const StmtTree &s);
  // Everything that the function does; also Body::root. `cx`: of its definition, with an empty body.
  NodeId functionBody(const Cx &cx, Fn &f, const FunctionTree &tree);
  // The body lets no exceptions out but those of throw(X).
  struct Thrown {
    QualType type;
    SourceLoc loc;
  };
  bool addThrown(const Cx &cx, const FunctionTypeTree &type, std::vector<Thrown> &out);
  bool limitExceptions(const Cx &cx, const FunctionTypeTree &type);
  // return e; `e`: None without a value.
  NodeId returnValue(const Cx &cx, NodeId e, SourceLoc loc);
  // ({ ... })
  NodeId statementExpression(const Cx &cx, const StmtTree &block, SourceLoc loc);
  bool staticAssert(const Cx &cx, const StaticAssertTree &t);
  void loopHints(const Cx &cx, const StmtTree &s);
  // &&name
  NodeId labelAddress(const Cx &cx, Identifier *name, SourceLoc loc);
  // What a condition says with the object of structured bindings.
  struct Decision {
    const StmtTree &statement;
    bool is_switch;
    NodeId value = NodeId::None;
  };
  // auto [a, b] = x; `value`: what is bound, or None for the initializer of the tree. `out`: the statements of the
  // block, or null for one of the namespace `scope`.
  bool bind(const Cx &cx, const BindingTree &t, NodeId value, SmallVector<NodeId> *out, DeclScope *scope = nullptr,
            Decision *decision = nullptr);
  // What a structured binding makes of a type.
  struct BoundParts {
    uint64_t count = 0;
    bool is_tuple = false;
    // Those of a class that is no tuple, and the class or base that has them.
    const Record *owner = nullptr;
    std::vector<const Field *> fields = {};
  };
  // Null after an error.
  std::optional<BoundParts> partsOf(const Cx &cx, QualType type, SourceLoc loc);
  // Whether the fields have names and are accessible; otherwise an error.
  bool mayBind(const Cx &cx, QualType type, const BoundParts &parts, SourceLoc loc);
  bool bindObject(const Cx &cx, const BindingTree &t, NodeId value, SmallVector<NodeId> *out, DeclScope *scope,
                  Decision *decision);
  bool decide(const Cx &cx, const Var &object, Decision &d, SmallVector<NodeId> &out);
  // The entity in the frame of the function that is read, or that of the symbol itself.
  void setEntity(const Cx &cx, Symbol &s, Decl *d);
  Decl *declareLocal(const Cx &cx, DeclTree &t);

  NodeId declareNode(const Cx &cx, Variable *v, NodeId init, SourceLoc loc);
  // `constant_name`: it is static constexpr, and has this name in the object file.
  Var *declareHidden(const Cx &cx, QualType type, NodeId value, SourceLoc loc, SmallVector<NodeId> &out,
                     const char *constant_name = nullptr);

private:
  // The names of the parameters stand for `params`.
  void nameParameters(const Cx &cx, const Fn &f, const FunctionTree &tree, std::span<Variable *const> params);
  void protect(BodyState &s, bool has_exit = false);
  bool checkJumps(const Cx &cx, bool has_error);
  // The attribute musttail: `n` returns what `s` has as the value, which was `e` before its conversion.
  NodeId tailCall(const Cx &cx, const StmtTree &s, NodeId e, NodeId n, SourceLoc loc);
  bool checkTailCall(const Cx &cx, const Node &call, SourceLoc loc);
  // Behind the body of a function: its labels and the jumps to them.
  bool checkLabels(const Cx &cx, const StmtTree &body, bool has_error);
  void flushSizes(const Cx &cx, SmallVector<NodeId> &out);
  Label *labelNamed(const Cx &cx, Identifier *name, SourceLoc loc, bool is_use = true);
  NodeId labelled(const Cx &cx, NodeId s, uint32_t first_label);
  NodeId lastValue(const Cx &cx, const ExprTree &tree);
  NodeId blockItems(const Cx &cx, const StmtTree &b, uint32_t scope, NodeId *value);
  // Adds the statement, or what it declares.
  bool item(const Cx &cx, const StmtTree &s, SmallVector<NodeId> &out);
  // A statement that is the body of another one.
  NodeId controlled(const Cx &cx, const StmtTree &s);
  template <class F> NodeId scoped(const Cx &cx, SourceLoc loc, F fn);
  bool initStatement(const Cx &cx, const StmtTree *s, SmallVector<NodeId> &out);
  NodeId condition(const Cx &cx, const StmtTree &s, bool is_switch, SmallVector<NodeId> &out);
  NodeId conditionOf(const Cx &cx, NodeId e, bool is_switch);
  NodeId loopCondition(const Cx &cx, const ExprTree &tree);
  NodeId ifStatement(const Cx &cx, const StmtTree &s, SourceLoc loc);
  bool discarded(const Cx &cx, const StmtTree &s);
  template <class F> bool unused(const Cx &cx, SourceLoc loc, F read);
  NodeId switchStatement(const Cx &cx, const StmtTree &s, SourceLoc loc);
  bool checkCases(const Cx &cx);
  NodeId caseValue(const Cx &cx, const ExprTree &e);
  NodeId caseStatement(const Cx &cx, const StmtTree &s, SourceLoc loc);
  NodeId labelledPart(const Cx &cx, const StmtTree &s, SourceLoc loc);
  NodeId loopBody(const Cx &cx, SmallVector<NodeId> &declarations, NodeId c, NodeId step, const StmtTree &body,
                  uint32_t scope, SourceLoc loc);
  NodeId whileStatement(const Cx &cx, const StmtTree &s, SourceLoc loc);
  NodeId forStatement(const Cx &cx, const StmtTree &s, SourceLoc loc);
  NodeId rangeFor(const Cx &cx, const StmtTree &s, SourceLoc loc);
  bool openLoop(const Cx &cx, const StmtTree &s);
  bool loopVariable(const Cx &cx, DeclTree &d, NodeId value, SmallVector<NodeId> &out);
  // Whether the class has members with these names.
  bool hasMembers(const Cx &cx, QualType type, std::string_view first, std::string_view second, SourceLoc loc);
  // begin and end of the object. One is Bad after an error.
  std::pair<NodeId, NodeId> rangeEnds(const Cx &cx, const Var &range, SourceLoc loc);
  bool isIterable(const Cx &cx, NodeId range, SourceLoc loc);
  // The number of steps from begin to end, which has to be a constant.
  bool rangeSize(const Cx &cx, const Var &range, size_t &size, SourceLoc loc);
  // What an expansion statement has a copy of its body for: one of `values`, one of `parts`, or begin + i.
  struct Elements {
    size_t size = 0;
    bool is_open = false;
    // The declaration of the loop variable with its initializer, and Cx::pack_index for that.
    std::vector<std::pair<DeclTree *, int32_t>> values = {};
    std::span<Decl *const> parts = {};
    // Whether the range is an lvalue, so that the parts are, too.
    bool is_lvalue = false;
    const Var *begin = nullptr;
    // Of the loop variable, and so of what its value is taken from.
    bool is_constexpr = false;
  };
  bool listElements(const Cx &cx, const StmtTree &s, Elements &elements);
  bool rangeElements(const Cx &cx, const StmtTree &s, Elements &elements, SmallVector<NodeId> &out);
  NodeId elementValue(const Cx &cx, const Elements &elements, size_t i, SourceLoc loc, SmallVector<NodeId> &out);
  NodeId expansion(const Cx &cx, const StmtTree &s, SourceLoc loc);
  NodeId rangeEnd(const Cx &cx, const Var &range, std::string_view name, bool is_member, SourceLoc loc);
  NodeId tryStatement(const Cx &cx, const StmtTree &s, SourceLoc loc);
  NodeId handlers(const Cx &cx, const StmtTree &s, NodeId tried, bool is_structor, SourceLoc loc);
  NodeId asmStatement(const Cx &cx, const AsmStmtTree &a, SourceLoc loc);
  bool asmOperands(const Cx &cx, std::span<const AsmOperandTree> trees, bool is_output, std::vector<AsmOperand> &out);
  NodeId gotoStatement(const Cx &cx, const StmtTree &s, SourceLoc loc);

  bool declarations(const Cx &cx, std::span<DeclTree *const> decls, SmallVector<NodeId> &out);
  Var *declareVariable(const Cx &cx, VariableTree &t);
  Var *createInBlock(const Cx &cx, const Specifiers &spec, QualType type, Identifier *name, SourceLoc loc);
  // `value`: that of an element of a range, or None for the initializer of the tree.
  bool initializeVariable(const Cx &cx, Var &v, const VariableTree &t, NodeId value, SmallVector<NodeId> &out);
  void setOpen(const Cx &cx, std::span<Symbol *const> names, SourceLoc loc);
  bool anonymousUnion(const Cx &cx, VariableTree &t, SmallVector<NodeId> &out);
  Var *createBinding(const Cx &cx, const BindingTree &t, QualType type, Identifier *name, SourceLoc loc, bool is_block,
                     DeclScope *scope);
  bool initializeBinding(const Cx &cx, const BindingTree &t, Var &v, NodeId value, SmallVector<NodeId> *out);
  // Declares a pack, whose elements are still to be set.
  std::span<Decl *> createPack(const Cx &cx, Symbol &s, size_t count, SourceLoc loc);
  bool bindParts(const Cx &cx, const BindingTree &t, Var &object, SmallVector<NodeId> *out, DeclScope *scope);
};

// Coroutines.cpp: Body::coroutine is set in the body of a coroutine. Its promise is null if that depends on parameters
// of a template, or after an error: then co_await and co_yield are open.
struct Coroutines : Part {
  using Part::Part;
  // At the beginning of the body: copies the parameters and makes the promise. `loc`: the first co_await. False after
  // an error.
  bool begin(const Cx &cx, Fn &f, SourceLoc loc, std::vector<Variable *> &copies);
  // The statement with the body and what the promise does around it.
  NodeId finish(const Cx &cx, const Fn &f, NodeId body);
  // co_await and co_yield
  NodeId await(const Cx &cx, const ExprTree &tree, SourceLoc loc);
  NodeId coReturn(const Cx &cx, const ExprTree *value, SourceLoc loc);

private:
  bool checkContext(const Cx &cx, Tok word, SourceLoc loc);
  Var *createPromise(const Cx &cx, QualType type, SourceLoc loc);
  bool beginOutline(const Cx &cx, SourceLoc loc);
  NodeId suspendAround(const Cx &cx, NodeId call, SourceLoc loc);
  bool hasMember(const Cx &cx, QualType type, std::string_view name, SourceLoc loc);
  NodeId callPromise(const Cx &cx, std::string_view name, std::span<const NodeId> args, SourceLoc loc);
  NodeId handle(const Cx &cx, SourceLoc loc);
  NodeId suspend(const Cx &cx, QualType awaiter, NodeId object, SourceLoc loc);
  NodeId awaitObject(const Cx &cx, NodeId e, const NameTree *operators, SourceLoc loc);
  NodeId returnToPromise(const Cx &cx, NodeId e, SourceLoc loc);
  QualType promiseType(const Cx &cx, const Fn &f, std::span<const QualType> params, SourceLoc loc);
  bool nameParams(const Cx &cx, const Fn &f, std::span<Variable *const> params, SmallVector<NodeId> &out,
                  SourceLoc loc);
  bool allocation(const Cx &cx, const Fn &f, SourceLoc loc);
  bool returnObject(const Cx &cx, const Fn &f, SourceLoc loc);
  bool canThrow(const Cx &cx, NodeId e);
};

// Lambdas.cpp
struct Lambdas : Part {
  using Part::Part;
  NodeId check(const Cx &cx, const LambdaTree &l, SourceLoc loc);
  // The bodies of the conversion to a pointer and of the function that this points to.
  void synthesize(const Cx &cx, Fn &f, SmallVector<NodeId> &statements);
  // Of a generic lambda without captures to a pointer to a function, or null.
  Function *conversionOf(const Cx &cx, Class &r, QualType to);
  // Sets lambda_link of the operator, the conversion to a pointer and the function that this points to.
  void link(Function &op, Function &conversion, Function &invoke);

private:
  Class *createClass(const Cx &cx, const LambdaTree &l, const Env *env, SourceLoc loc);
  bool capture(const Cx &cx, const Cx &own, const Cx &inside, const CaptureTree &c);
  bool captureNamed(const Cx &cx, const Cx &inside, const LambdaTree &l, SourceLoc loc);
  bool callsStatic(const Cx &cx, const ExprTree &call, const LambdaTree &l, SourceLoc loc);
  NodeId captureValue(const Cx &cx, const Capture &c, SourceLoc loc);
  bool captureValues(const Cx &cx, const Class &r, std::span<const NodeId> inits, SourceLoc loc,
                     SmallVector<NodeId> &values);
  NodeId objectOf(const Cx &cx, const Class &r, std::span<const NodeId> values, SourceLoc loc);
  void setNumber(Class &r);
};
} // namespace lamvil::front

// The parts of the unit.
#include "Front/Classes.h"
#include "Front/Initialization.h"
#include "Front/Nodes.h"
#include "Front/Operators.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// The unit
//===----------------------------------------------------------------------===//

class Unit {
public:
  const ParserOptions &options;
  Diagnostics &diags;
  Arena &arena;
  IdentifierTable &identifiers;
  Client &client;
  const OwnedVec<Token> &tokens;
  TypeTable types;
  TranslationUnit &unit;
  // Errors that nobody expects.
  Errors loud;
  // Null if nobody wants them.
  std::unique_ptr<References> references;
  // What `references` reports of the preprocessor, if it has recorded that.
  const PreprocessingRecord *preprocessing = nullptr;

  // Trees, scopes and symbols. A trial that fails frees its own up to `kept`, where something was read that stays.
  Arena trees;
  Arena::Mark kept = {};
  uint32_t num_kept = 0;
  void keepTrees() { kept = trees.mark(), ++num_kept; }
  // How many trees were read that entities can refer to once their declaration or body was checked: of classes,
  // functions, static variables and lambdas.
  uint32_t num_lasting = 0;

  Scope global;
  DeclScope global_names;
  std::deque<Env> envs;
  std::deque<Overloads> overloads;
  // Those that the arena cannot have: they have destructors.
  std::deque<Tmpl> owned;
  std::unordered_multimap<const Decl *, const Record *> friend_owners;
  // Constructors that a class inherits through one more of its bases.
  std::unordered_multimap<const Function *, Function *> also_inherited;
  // The copies that Classes::passingOn made of inherited constructors.
  std::unordered_multimap<const Function *, Function *> variadic_copies;
  // The friend of an instance that defines a function or template that something else has declared: it has its own Env.
  std::unordered_map<const Decl *, const Decl *> friend_definitions;
  // What template template parameters stand for in signatures, by Template::index.
  std::unordered_map<uint64_t, Tmpl *> param_templates;
  std::map<std::pair<const Type *, std::string>, Variable *> argument_objects;
  // What the attribute enable_if says, as functions with the same parameters.
  std::unordered_map<const Function *, Fn *> enable_conditions;
  // For each of these the declaration with the attribute, which has the parameters.
  std::unordered_map<const Function *, const FunctionTree *> condition_trees;
  std::map<std::pair<const Decl *, const Identifier *>, uint32_t> local_numbers;
  // The classes of lambdas by Cx::default_of and Cx::pack_index: all uses of a default argument have the same.
  std::map<std::tuple<const Decl *, const LambdaTree *, int32_t>, Class *> default_lambdas;
  // Functions and variables of the file that only blocks declare, and builtin functions that a call has declared.
  std::unordered_map<const Identifier *, Entity *> block_externals;
  // Definitions of extern "C" functions: a declaration in another namespace is the same function.
  std::unordered_multimap<const Identifier *, Symbol *> c_definitions;
  // Those of namespaces that only blocks, or friend declarations in instances, have declared so far.
  std::unordered_multimap<const Identifier *, Decl *> unseen;
  // C: arrays with the last bounds that blocks gave them, which are not visible outside.
  std::unordered_map<const Var *, QualType> inner_types;
  // C23: structures that are being compared.
  struct ComparedTags {
    const Class *a, *b;
    bool operator==(const ComparedTags &) const = default;
  };
  OwnedVec<ComparedTags> compared_tags;
  // Fields and using-declarations that are being made.
  struct MemberInProgress {
    const Class *parent;
    const Symbol *symbol;
    bool operator==(const MemberInProgress &) const = default;
  };
  OwnedVec<MemberInProgress> members_in_progress;
  // Declarations of headers that wait until a lookup finds the symbol.
  std::unordered_map<const Symbol *, std::vector<DeclTree *>> waiting;
  uint32_t num_unnamed = 0;
  QualType va_list_type;
  Function *operator_new[2] = {}, *operator_delete[2] = {};
  uint32_t num_orders = 0;
  // The order of the code that is analyzed, which can be long after it was read. at_reader: num_orders, while the parser
  // reads something that waited. sees_all: in instances and at the end of the file.
  static constexpr uint32_t sees_all = ~0u, at_reader = ~0u - 1;
  uint32_t seen_order = sees_all;
  // Whether the class `type`, or that of the elements of an array, ends behind the code that is analyzed, where it is
  // incomplete. Only for questions that both answers are valid for, not for errors: classes are sometimes completed
  // earlier than in clang. `has_bases`: it is enough that the bases are known, as they are between the braces.
  bool endsLater(QualType type, bool has_bases = false) const {
    if (seen_order == sees_all)
      return false;
    while (type->isArray())
      type = type.element();
    if (!type->isRecord())
      return false;
    const auto &c = as<Class>(*type->record);
    const ClassTree *const t = c.tree ? c.tree->definition : nullptr;
    return t && !c.instance && !c.is_local &&
           (has_bases ? t->begin_order : t->end_order) > (seen_order == at_reader ? num_orders : seen_order);
  }
  // Names of members that are templates: only behind these "<" can open arguments after "x.".
  std::unordered_set<const Identifier *> member_templates;
  // Of members that are not public: the answer depends on who asks.
  uint64_t num_access_checks = 0;
  // Names of class templates, which classes derived from them have as members, too: x.A<int>::f.
  std::unordered_set<const Identifier *> class_templates;
  // Functions that an attribute says to emit: what declares them again does not wait.
  std::unordered_set<const Identifier *> emitted_names;
  // In C: names of "extern inline" gnu_inline definitions that waited. A use in front of one, in code that waited too,
  // does not read it.
  OwnedVec<Identifier *> inline_only_names;
  std::deque<Waiting> waiting_names;
  size_t num_read = 0;
  // Calls `fn` with a parser that sees what is declared up to `order`.
  template <class F> void withReader(uint32_t order, F fn);
  // One in another.
  std::vector<std::unique_ptr<Parser>> readers;
  // The members of local classes, which are checked later, can name their variables.
  std::vector<std::unique_ptr<hir::Body>> failed_bodies;
  // Functions that got a body. The Unit frees those that nothing else did.
  OwnedVec<Function *> with_bodies;
  void setBody(Function &f, std::unique_ptr<hir::Body> body) {
    f.body = body.release();
    with_bodies.push(&f);
  }
  size_t num_readers = 0;
  // Constructors to those that they delegate to.
  std::unordered_map<const Function *, const Function *> delegates;
  // Instances with explicit specializations of member enumerations, and the enumerators that only they have.
  std::unordered_map<const Class *, Scope *> special_enums;
  Symbol *findEnumerator(const Class &c, const Identifier *id) const {
    const auto it = special_enums.empty() ? special_enums.end() : special_enums.find(&c);
    return it == special_enums.end() ? nullptr : it->second->find(id);
  }
  unsigned num_init_functions = 0, num_thread_initializers = 0;

  Lookup lookup{*this};
  Types type_trees{*this};
  Declarations decls{*this};
  Templates templates{*this};
  Deductions deduction{*this};
  Encoding encoding{*this};
  Expressions exprs{*this};
  Statements stmts{*this};
  Lambdas lambdas{*this};
  Coroutines coroutines{*this};
  Nodes nodes{*this};
  Builtins builtins{*this};
  Constants constants{*this};
  Overloading overloading{*this};
  Initialization init{*this};
  Operators operators{*this};
  Traits traits{*this};
  Classes classes{*this};
  Emission emission{*this};

  Unit(const ParserOptions &options, Diagnostics &diags, Arena &arena, IdentifierTable &identifiers,
       const OwnedVec<Token> &tokens, Client &client, TranslationUnit &unit);
  ~Unit();
  void run();
  bool waitsAt(SourceLoc loc) const;
  // Reads the declaration as if the parser was there.
  void read(Waiting &w, uint32_t number);
  // Where the trees are that a body consists of.
  struct BodyTrees {
    const FunctionTree *function = nullptr;
    Arena::Mark start = {}, end = {}, kept = {};
    uint32_t num_kept = 0, num_lasting = 0;
  };
  // Of a parameter that has none yet.
  void createSymbol(ParamTree &p);
  BodyTrees startBody(const FunctionTree &f) const { return {&f, trees.mark(), {}, kept, num_kept, num_lasting}; }
  // The last one that was read.
  BodyTrees last_body;
  // Reads the body before its check, which needs it.
  void readBody(FunctionTree &f);
  // Reads the body for a check, and frees its trees behind that. That of a template stays for its instances, unless
  // only the template itself is checked.
  class BodyReader {
    Unit &u;
    FunctionTree &f;
    const bool stays;
    BodyTrees own;

  public:
    BodyReader(Unit &u, FunctionTree &f, bool is_pattern);
    ~BodyReader();
  };
  // All members, in order.
  void readMembers(ClassTree &c);
  // Puts those that were read late into ClassTree::members.
  void joinMembers(ClassTree &c);
  // Reads the definitions and specializations that wait and can be of `t`. Whether there were any. Not for something
  // that only needs the name or the type: a class may be in progress that they need.
  bool readDefinitions(const DeclTree *t);
  // Reports it unless it has the type of an expression with an error.
  void error(SourceLoc loc, std::string message);
  void unsupported(SourceLoc loc, std::string feature);
  // How often something failed without a message because of an earlier error.
  unsigned num_doubts = 0;
  // Names of what an error keeps from being declared, and of functions and classes that have one but can be found.
  std::unordered_set<std::string_view> broken, broken_classes;
  void setBroken(const Identifier *name) {
    if (name)
      broken.insert(name->name);
  }
  bool isBroken(const Identifier *name) const { return name && broken.contains(name->name); }
  // See Errors::follow.
  bool isAnyBroken(Subjects about, bool is_lookup) const;
  // C: functions that are given to the client only if something uses them, in the order of the source.
  OwnedVec<Fn *> deferred;
  // The lists that #pragma clang attribute made. The first one is empty.
  OwnedVec<AttributeTrees> pushed_attributes;
  // Of #pragma weak. In C++ this concerns later declarations in "C".
  OwnedVec<Identifier *> weak_names;
  // Of #pragma redefine_extname: names in C and those of their symbols.
  struct NewName {
    Identifier *name;
    std::string_view asm_name;
  };
  OwnedVec<NewName> new_names;
  void redefineName(Entity &e);
  // Key functions that are defined "inline". Emitted in the order of the file, not in that in which they were read.
  OwnedVec<Fn *> key_functions;
  // What has a body or an initializer that nothing may use, and what only those use.
  OwnedVec<Decl *> unchecked;
  // Functions that override another one where an operand of noexcept decides whether they may.
  struct Overrider {
    const Fn *function, *overridden;
  };
  OwnedVec<Overrider> overriders;
  // Not of the system: declarations of headers that waited, and templates with classes as types of parameters.
  OwnedVec<DeclTree *> unnamed;
  // Definitions of functions in templates.
  OwnedVec<FunctionTree *> patterns;
  // Definitions of classes in templates.
  OwnedVec<ClassTree *> class_patterns;
  // Functions and variables with an explicit instantiation, which need a definition in the end.
  struct Instantiated {
    const Entity *entity;
    SourceLoc loc;
  };
  OwnedVec<Instantiated> instantiated;
  // Instances of templates that are not of the system. Those of which a program only names a member are completed
  // behind the outermost declaration, for their errors, but not while a declaration that waited is read.
  OwnedVec<Class *> instances;
  void completeInstances();
  // Looks for more errors in a body that nothing may use.
  void checkUnused(Fn &f) {
    if (!hasErrors())
      client.check(f, *f.body);
  }
  // Whether instances that need each other have used most of the stack.
  const char *stack_begin = nullptr;
  size_t stack_size = 0;
  bool isStackLow() const {
    return size_t(stack_begin - static_cast<const char *>(__builtin_frame_address(0))) > stack_size;
  }
  // Nothing is generated then.
  bool hasErrors() const { return diags.has_failed || diags.num_earlier || loud.is_silent; }
  // Gives the client what was used, and the functions that initialize variables. Everything is declared.
  void finish();
  void finishC();
  // False after an error behind which there is nothing more to say.
  bool checkDefined(const Entity &e);
  // Uses the definition that another namespace has.
  void useCDefinition(const Fn &f);
  bool since(LangOptions::Standard s) const { return options.lang.standard >= s; }
  std::string print(QualType t) const { return hir::print(t, options.lang.isCXX()); }
  template <class T> T *create(DeclKind kind, SourceLoc loc, Identifier *name, QualType type) {
    T *d;
    if constexpr (std::is_trivially_destructible_v<T>)
      d = arena.create<T>();
    else
      d = &owned.emplace_back();
    d->kind = kind, d->loc = loc, d->name = name, d->type = type;
    return d;
  }
};

template <class Tree, class F> bool Expressions::expand(const Cx &cx, const Tree &t, F fn, bool from_last) {
  Templates::PackShape shape;
  if (!u.templates.shapeOf(cx, patternOf(t), shape, cx.loc(t.extent)))
    return false;
  // A pack that stands for itself is like one element.
  if (shape.is_open)
    return fn(cx);
  const size_t count = shape.expansions.size();
  for (size_t i = 0; i != count; ++i)
    if (!fn(cx.withPack(int32_t(from_last ? count - 1 - i : i))))
      return false;
  return true;
}
} // namespace lamvil::front
