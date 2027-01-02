//===- HIR.h - Typed expressions and statements -----------------*- C++ -*-===//
#pragma once

#include "HIR/Decl.h"

namespace lamvil::hir {
enum class NodeKind : uint8_t {
  // Expressions. a, b, c: operands.
  // int_value, extended as the type says. Also pointers.
  IntConst,
  // int_value: the bits in the format of the type.
  FloatConst,
  // a: number in Body::strings.
  String,
  // decl: a Variable or Function.
  DeclRef,
  // a: the value, which has the type; it is evaluated by the node that owns it. extra: 1 if it is known to be the
  // address of an object.
  Opaque,
  // Reads the object a. extra: 1 for a parameter that the function hands on as an argument.
  Load,
  // a: an array or function; the result points to it or its first element.
  Decay,
  // Between scalars, or anything to void. extra: the CastRule of constant expressions.
  Cast,
  // An array of a's type to one of the same size, or a vector to another type.
  BitCast,
  // A vector whose elements are all a.
  Splat,
  // a: a member; the type is a union.
  ToUnion,
  AddressOf,
  Deref,
  // a: the record, decl: the field.
  Member,
  // a: a vector, b: the index.
  Element,
  Neg,
  Not,
  LogicalNot,
  // a: a complex number, or a real one.
  Real,
  Imag,
  // a, b: the parts.
  MakeComplex,
  Conj,
  Mul,
  Div,
  Rem,
  Add,
  Sub,
  // extra: 1 if the left operand has a sign and the standard is older than C++20.
  Shl,
  Shr,
  And,
  Xor,
  Or,
  // The comparisons. extra: 1 for iseqsig() and functions like isless(), where FE_INVALID differs from the operator.
  Less,
  Greater,
  LessEqual,
  GreaterEqual,
  Equal,
  NotEqual,
  // a: a pointer, b: an integer of 64 bits that counts objects. extra: 1 if b is evaluated first.
  PointerAdd,
  PointerDiff,
  LogicalAnd,
  LogicalOr,
  // extra: 1 if constant expressions fold the chosen arm: __builtin_constant_p(x) ? x : 0.
  Conditional,
  // a ?: b. c: Opaque for the value of a, d: it as a condition.
  ConditionalOrValue,
  Comma,
  // a: the object, b: the value.
  Assign,
  // a: the object, b: the operand or None, c: the new value, which uses the nodes d and d + 1: Opaque for the value of
  // a and b. The result is the new value, or the old one with the flag Postfix. extra: 1 for ++a and --a in C++.
  Update,
  // a: a pointer to the function, b: where the arguments are in Body::lists, c: how many there are. extra: 1 if the
  // second one is evaluated before the first, as in an assignment.
  Call,
  // extra: which one; a: 0, b, c as in Call.
  BuiltinCall,
  // a: the address of a va_list.
  VAArg,
  // decl: the variable that it initializes, a: InitList or its value.
  CompoundLiteral,
  // b, c: the entries in Body::inits. Bytes without an entry are 0. extra: ZeroFirst for a list without entries that
  // sets its space to 0 before the entries that follow it in the enclosing list.
  InitList,
  // a: a Block, b: the value, or None.
  StatementExpr,
  // decl: a Label.
  LabelAddress,

  // Expressions of C++.
  // decl: the first declaration of the name, a: the object it is a member of, or None, b: the number of the
  // set in the front end. extra: OverloadFlags.
  OverloadSet,
  // b, c: the values in Body::lists. d: the location of the closing brace, or 0 if the source has none.
  BracedList,
  // In a BracedList: a: the value, name: the field; see Initialization::DesignatorKind for others.
  Designator,
  // decl: the constructor, a, b: the arguments in Body::lists. extra: ConstructFlags.
  Construct,
  // Every element of an array is initialized with a.
  Fill,
  // a: the value. Its temporaries are destroyed after it.
  FullExpr,
  // a: an object, b: the number of the direct base of its class.
  ToBase,
  // a: an object that is the base b of one of the type.
  ToDerived,
  // a: a pointer, c: another one that uses the Opaque d for a. The result is null if a is.
  AdjustPointer,
  // As Call::a: the function decl from the virtual table of the first argument. extra: the Variant of a destructor.
  VirtualCallee,
  // a, extra: as in Call::a and the first argument: the function that the member pointer a points to.
  MemberCallee,
  // decl: a Field or Function; b: an adjustment in bytes. The type is a member pointer.
  MemberConstant,
  // a: an object, b: a pointer to a member that is data.
  MemberAccess,
  // a: a member pointer, b: IntConst: the bytes to add.
  AdjustMemberPointer,
  // a: number in Body::news.
  New,
  // a: the pointer, decl: the function that frees, extra: DeleteFlags.
  Delete,
  // a: the object, decl: a destructor, extra: 1 for a virtual call.
  Destroy,
  // a: the initial value of the exception object, or None to throw again.
  Throw,
  // a: an object whose dynamic type is asked for, or None; b: Opaque with the type.
  TypeInfoOf,
  // a: a pointer; the type is a pointer, too.
  DynamicCast,
  // decl: a Record, a: which of its vtablePointers: the address that an object of the class has there.
  VTableAddress,
  // a: a comparison of three ways of scalars: b: the type of the result.
  ThreeWay,
  // a: number in Body::awaits. The result is that of its resume.
  Await,

  // Statements. An expression is one, too.
  // extra: 1 for [[fallthrough]].
  Null,
  // b, c: the statements in Body::lists, a: its scope, d: the SourceLoc of its closing brace or 0.
  Block,
  // a: condition, b: then, c: else or None. extra: the Likelihood of the condition.
  If,
  // a: condition, b: body.
  While,
  // a: body, b: condition.
  Do,
  // a: beginning, b: condition, c: step, d: body; all but the last may be None. extra: whether it has a scope, which
  // is that of the node after it.
  For,
  // The number of the scope of the For before it in a.
  ForScope,
  // a: the body of a loop, b: the step, which a continue in the body goes to.
  LoopBody,
  // a: condition, b: body, c: the first Case.
  Switch,
  // a: statement, b: IntConst or None for default, c: the end of a range or None, d: the next Case.
  Case,
  // decl: the label, a: the statement.
  LabelStatement,
  Goto,
  // a: the address.
  IndirectGoto,
  Break,
  Continue,
  // a: the value or None. extra: ReturnFlags.
  Return,
  // decl: a local variable, a: its initializer or None, b: its size in bytes if its type is variable.
  Declare,
  // a: number in Body::assembly.
  Asm,
  Unreachable,

  // Statements of C++.
  // a: the object, b: its value. extra: InitializeFlags.
  Initialize,
  // a: the object, whose pointers to virtual tables are set for the class of the function.
  SetVPtrs,
  // a: a part of the object that the function destroys at its end. extra: InitializeFlags.
  DestroyLater,
  // a: the block, b, c: the Handlers in Body::lists. extra: 1 if it is the body of a constructor or destructor.
  Try,
  // a: number in Body::handlers. The type is what it catches, and void for all.
  Handler,
  // decl: a variable with static storage, a: its value or None, for the initialization at run time.
  GuardedInit,
  // a: the call of return_value or return_void, or None. The coroutine goes on with its last await.
  CoReturn,
  // a: what the source has as the body; the rest is in Body::coroutine.
  CoroutineBody,
};

inline bool isExpression(NodeKind k) { return k < NodeKind::Null; }

// The attribute [[likely]] or [[unlikely]] of a substatement, or Unknown if there is none.
enum class Likelihood : uint8_t { Unknown, Likely, Unlikely };
inline Likelihood opposite(Likelihood x) {
  return x == Likelihood::Unknown ? x : x == Likelihood::Likely ? Likelihood::Unlikely : Likelihood::Likely;
}

struct Node {
  enum : uint8_t {
    // It is an object, not a value.
    LValue = 1,
    // Update: the result is the old value.
    Postfix = 2,
    // Not an Update: named by a structured binding.
    Binding = 2,
    // BuiltinCall: several elements of a vector that is an object.
    Components = 2,
    // IntConst: written as a number.
    Literal = 2,
    // PointerAdd: written as a subscript, which &*a[i] and a + i are not.
    Subscript = 2,
    // Between parentheses, for warnings.
    Paren = 4,
    // A cast or a constant that the source did not write.
    Implicit = 8,
    // A statement: a label in it can be reached from outside.
    HasLabel = 16,
    // In an operand that is not evaluated: it throws nothing.
    Unevaluated = 32,
    // Not an integer constant expression, though its value is known.
    Folded = 64,
    // With LValue: an object that nothing refers to afterwards.
    XValue = 128,
  };
  NodeKind kind = NodeKind::Null;
  uint8_t flags = 0;
  uint16_t extra = 0;
  SourceLoc loc = 0;
  QualType type = {};
  union {
    struct {
      NodeId a, b;
      union {
        struct {
          NodeId c, d;
        };
        const Decl *decl;
        Identifier *name;
      };
    };
    unsigned __int128 int_value = 0;
  };

  bool is(NodeKind k) const { return kind == k; }
  bool isLValue() const { return flags & LValue; }
  bool isXValue() const { return flags & XValue; }
};
static_assert(sizeof(Node) == 32);

enum OverloadFlags : uint16_t {
  // The name had a scope: no lookup by the types of the arguments, and no virtual call.
  Qualified = 1,
  // Between parentheses, or after &.
  Parenthesized = 2,
  AddressTaken = 4,
  // The object is not written: this.
  ImplicitObject = 8,
};
enum ConstructFlags : uint16_t {
  // All bytes become 0 before.
  ZeroFirst = 1,
  // The object is a base of another.
  BaseVariant = 2,
};
enum ReturnFlags : uint16_t {
  // It is a copy of the variable in the place of the result; constants need it.
  ReturnInPlace = 1,
  // It is a Call that takes the place of the function.
  ReturnTailCall = 2,
};
enum CastRule : uint16_t {
  AnyCast,
  ReinterpretCast,
  // The address of what __builtin_bit_cast reads.
  CastOfBits,
  // Before C++26, only the standard library may do it.
  CastFromVoid,
};
enum DeleteFlags : uint16_t {
  DeleteArray = 1,
  DeleteSized = 2,
  DeleteAligned = 4,
  DeleteDestroying = 8,
  DeleteGlobal = 16
};
enum InitializeFlags : uint16_t {
  // Only the complete object has this part.
  OfVirtualBase = 1,
  // The object is a base.
  OfBase = 2,
  // The whole object, by another constructor.
  OfDelegate = 4,
};

// An expression with new.
struct NewInfo {
  const Function *allocate, *free;
  // After the size, and the alignment if has_align.
  std::span<const NodeId> placement;
  // The type of one object, and how many there are, or None. constant_count: the elements that have a value of their
  // own in the initializer.
  QualType type;
  NodeId count;
  // The value, or None. Of an array: one InitList or Fill for all.
  NodeId init;
  // The elements after the first ones in init have this value.
  NodeId filler;
  uint64_t num_inits;
  bool has_align, frees_with_size, may_return_null, frees_with_align;
  // Bytes in front of an array for its size.
  uint32_t cookie;
};

// A part of an object and its value.
struct Init {
  uint64_t offset;
  NodeId value;
  // The number + 1 of the member that the outermost union around the part gets, or 0 if it is not known.
  uint32_t member = 0;
  // Null unless it is a bit-field.
  const Field *bit_field;

  Init() = default;
  Init(uint64_t offset, NodeId value, const Field *bit_field) : offset(offset), value(value), bit_field(bit_field) {}
};

struct StringLiteral {
  std::span<const uint8_t> bytes;
  uint8_t char_size;
  bool is_utf8 = false;
};

struct AsmOperand {
  std::string_view constraint, name;
  // Outputs: the object.
  NodeId value;
};

struct AsmStatement {
  std::string_view text;
  std::span<AsmOperand> outputs, inputs;
  std::span<std::string_view> clobbers;
  // Of asm goto: where the text may jump to.
  std::span<const Label *> labels;
  // Only the text, in which % has no meaning.
  bool is_basic;
  // Has an effect besides the outputs: declared volatile, without outputs, or asm goto.
  bool is_volatile;

  // The number of the operand [name], or -1.
  int operandNamed(std::string_view name) const {
    int i = 0;
    for (std::span<AsmOperand> list : {outputs, inputs})
      for (const AsmOperand &o : list) {
        if (o.name == name)
          return i;
        ++i;
      }
    return -1;
  }
  // The index in `labels` of %l[name] and of %l followed by `number`, or -1. An output with "+" counts twice.
  int labelNamed(std::string_view name) const {
    auto it = std::ranges::find_if(labels, [&](const Label *l) { return l->name->name == name; });
    return it == labels.end() ? -1 : it - labels.begin();
  }
  int labelNumbered(size_t number) const {
    const size_t first = outputs.size() + inputs.size() +
                         std::ranges::count_if(outputs, [](const AsmOperand &o) { return o.constraint[0] == '+'; });
    return number - first < labels.size() ? int(number - first) : -1;
  }
};

// catch (T x) { }
struct HandlerInfo {
  NodeId block;
  // Null without a name. Of a class: its value is init, which uses object, an Opaque for the address of the exception.
  const Variable *variable;
  NodeId init, object;
};

// co_await. The nodes behind `awaiter`, which is the address of an object, use `object`, an Opaque for it.
struct AwaitInfo {
  NodeId awaiter, object;
  // A bool: whether the coroutine goes on at once.
  NodeId ready;
  // Nothing, a bool that is false if the coroutine goes on, or the address of the frame that is resumed next.
  NodeId suspend;
  NodeId resume;
};

// What a coroutine does around its statements. Its parameters are copied to the frame, and the body uses the copies.
struct Coroutine {
  // An Opaque for the address of the frame.
  NodeId frame = NodeId::None;
  // Declares of the copies.
  std::span<const NodeId> params = {};
  const Variable *promise = nullptr;
  // The Declare of the promise.
  NodeId promise_declaration = NodeId::None;
  // If the object that promise.get_return_object() gives is not the result itself: its Declare, or an expression.
  NodeId return_object = NodeId::None;
  // A Return. Without a return_object its value is that object. None: the function returns nothing.
  NodeId result = NodeId::None;
  // Awaits, as full-expressions.
  NodeId initial_suspend = NodeId::None, final_suspend = NodeId::None;
  // promise.unhandled_exception(), or None without exceptions.
  NodeId unhandled_exception = NodeId::None;
  // The CoReturn at the end of the body, or None: the program must not get there.
  NodeId fallthrough = NodeId::None;
  // The function that gets the size of the frame and then `placement`. If `failure`, a Return, is not None, it may
  // return null, and then the function returns that.
  const Function *allocate = nullptr, *deallocate = nullptr;
  std::span<const NodeId> placement = {};
  NodeId failure = NodeId::None;
  bool frees_with_size = false;
};

struct Scope {
  uint32_t parent;
  uint32_t depth;
};

// The nodes of one function, or of the initializers at file scope. Operands come before their users.
class Body {
public:
  OwnedVec<Node, NodeId> nodes;
  OwnedVec<NodeId> lists;
  OwnedVec<Init> inits;
  OwnedVec<StringLiteral> strings;
  OwnedVec<AsmStatement> assembly;
  // 0 is that of the whole function.
  OwnedVec<Scope> scopes;
  OwnedVec<NewInfo> news;
  OwnedVec<HandlerInfo> handlers;
  OwnedVec<AwaitInfo> awaits;
  // The statement of the function, or None.
  NodeId root = NodeId::None;
  // Labels whose address is taken.
  OwnedVec<const Label *> taken_labels;
  bool has_computed_goto = false;
  // A computed goto, or a goto back to a label in a block that it is not in: it may pass any declaration.
  bool has_jump_into_block = false;
  // Jumps can leave expressions.
  bool has_statement_expression = false;
  // #pragma STDC FENV_ACCESS ON: operations on floating-point numbers depend on the rounding mode and set exception
  // flags.
  bool is_strict_fp = false;
  // Null unless it is that of a coroutine.
  Coroutine *coroutine = nullptr;
  // throw(X): only exceptions of the types in `thrown` get out; std::unexpected() is called for others.
  bool limits_exceptions = false;
  OwnedVec<QualType> thrown;

  Node &operator[](NodeId n) { return nodes[n]; }
  const Node &operator[](NodeId n) const { return nodes[n]; }
  std::span<const NodeId> list(const Node &n) const { return lists.slice(uint32_t(n.b), uint32_t(n.c)); }
  // The arguments of a Construct.
  std::span<const NodeId> argsOf(const Node &n) const { return lists.slice(uint32_t(n.a), uint32_t(n.b)); }
  std::span<const Init> initsOf(const Node &n) const { return inits.slice(uint32_t(n.b), uint32_t(n.c)); }
  void clear() {
    nodes.clear(), lists.clear(), inits.clear(), strings.clear(), assembly.clear(), scopes.clear();
    news.clear(), handlers.clear(), awaits.clear();
    coroutine = nullptr;
    taken_labels.clear(), has_computed_goto = has_jump_into_block = has_statement_expression = false;
    is_strict_fp = false;
    thrown.clear(), limits_exceptions = false;
    root = NodeId::None;
  }
};
} // namespace lamvil::hir
