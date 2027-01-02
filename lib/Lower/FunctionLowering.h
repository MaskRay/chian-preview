//===- FunctionLowering.h - The body of one function ------------*- C++ -*-===//
#pragma once

#include "Lower/Lower.h"

namespace lamvil::hir {
// A pointer and a number of bytes, which are added when it is needed.
struct Address {
  OpId base = OpId::None;
  int64_t offset = 0;
};

// An object in memory.
struct Place {
  Address address;
  QualType type;
  uint32_t align = 1;
  bool is_volatile = false;
  // The address is that of the record.
  const Field *bit_field = nullptr;
  // Types say nothing about what aliases it.
  bool may_alias = false;
  // It is a part of an object of this class, which begins outer_offset bytes before it; null: not known.
  const Record *outer = nullptr;
  uint64_t outer_offset = 0;
  // Set for variables, temporaries, results in registers and objects of a new without placement: no other object is in
  // the tail padding, and registers can be stored in full.
  bool is_whole_object = false;

  bool isAtomic() const { return type->kind == TypeKind::Atomic; }
};

// A complex number has two parts; imaginary is None if it is real.
struct ComplexValue {
  OpId real = OpId::None, imaginary = OpId::None;
};

// Whether `n` names a variable of the file in rsp: register unsigned long sp asm("rsp"). It has no address.
bool isStackPointer(const Node &n);

class FunctionLowering {
  enum class LabelId : uint32_t { None = ~0u };
  // The index in Module::loop_facts.
  static constexpr uint32_t FiniteLoop = 1;
  struct LabelState {
    BlockId block = BlockId::None;
    uint32_t num_uses = 0;
    // The label is the start of a loop that ends or has an effect. Set after the branch into the loop: only those that
    // come later lead back.
    bool is_finite_loop = false;
  };
  // The successors of a block, in succ_labels.
  struct Edges {
    uint32_t first = 0, count = 0;
  };
  struct Incoming {
    OpId phi;
    BlockId pred;
    OpId value;
  };
  // What to do at the end of a scope or when an exception leaves it.
  struct Cleanup {
    enum Kind : uint8_t {
      // Gives back the memory of a variable array.
      RestoreStack,
      // attribute((cleanup))
      CallFunction,
      Destroy,
      // The first elements of an array: value is a slot with how many there are.
      DestroyElements,
      // The memory of an object that new could not initialize.
      Free,
      FreeException,
      EndCatch,
      AbortGuard,
      // The handlers of a try block.
      Try,
      // Nothing leaves a function that is noexcept.
      Terminate,
      // Only the types of Body::thrown do.
      Filter,
      // The memory of the object in the slot `value` has no use anymore. Exceptions that run another cleanup inside
      // of
      // it do this, too.
      EndLifetime,
      // An exception leaves f.resume: the coroutine is done.
      LeaveCoroutine,
    } kind;
    uint32_t scope;
    // For the normal way out, and for exceptions.
    bool is_normal = true, is_unwinding = false;
    // For jumps out of the expression although not for its end, where something else owns the object.
    bool is_jumping = false;
    OpId value = OpId::None;
    const Variable *variable = nullptr;
    // Destroy: of the object, which is at the address.
    QualType type = {};
    Address address = {};
    Variant variant = Variant::Complete;
    // Destroy: a base, for the table of tables.
    Subobject part = {};
    // Free: the function, and its arguments after the pointer.
    const Function *function = nullptr;
    std::vector<OpId> args = {};
    std::vector<Param> params = {};
    // Try: the statement.
    NodeId node = NodeId::None;
    // EndCatch: the destructor of the exception may throw. Free: what a destroying operator delete calls.
    bool may_unwind = false;
    // value, args and the base of address are slots with the values.
    bool is_spilled = false;
    // A slot with a byte that says whether there is something to do, or None.
    OpId active = OpId::None;
    // The place where it was added.
    BlockId added_in = BlockId::None;
    OpId added_after = OpId::None;
    // Where calls go that throw, and where exceptions from cleanups inside of it go on.
    LabelId pad = LabelId::None, dispatch = LabelId::None;
  };
  struct Target {
    LabelId label;
    uint32_t num_cleanups;
  };
  struct SwitchState {
    std::vector<NodeId> cases;
    std::vector<LabelId> labels;
    size_t next = 0;
  };
  struct OpaqueValue {
    NodeId node;
    ComplexValue value;
  };

  Lowering &l;
  ModuleInfo &m;
  const Function &fn;
  const Body &body;
  FunctionInfo &info;
  Func &f;
  const Variant variant;

  // The block that ops are appended to; None in code that nothing reaches.
  BlockId block = BlockId::None;
  // The block follows an op that does not return.
  bool is_dead_block = false;
  // Some block may have no predecessor.
  bool has_dead_blocks = false;
  OwnedVec<LabelState, LabelId> labels;
  OwnedVec<Edges, BlockId> edges;
  OwnedVec<LabelId> succ_labels;
  OwnedVec<Incoming> incoming;
  std::vector<Cleanup> cleanups;
  // Exceptions go to the cleanups before this one.
  size_t unwind_limit = ~size_t(0);
  // An exception from a cleanup while another is handled ends the program.
  bool is_unwinding = false;
  LabelId terminate_label = LabelId::None, resume_label = LabelId::None;
  OpId exception_slot = OpId::None, selector_slot = OpId::None;
  // The end of the block before the outermost conditional operator of the full-expression.
  BlockId conditional_block = BlockId::None;
  // The number of cleanups before the outermost full-expression that is not finished, in the statement expression.
  uint32_t num_before_expression = ~0u;
  // The statement expressions around this place: their scopes, and the cleanups before each and before the
  // full-expression that it is in.
  struct OpenExpression {
    uint32_t scope, num_cleanups, num_before_expression;
  };
  std::vector<OpenExpression> open_expressions;
  // Destructors of temporaries of the full-expression that live on.
  std::vector<Cleanup> extended;
  // Of constructors and destructors of bases: the table of tables.
  OpId vtt = OpId::None;
  // The part of the object that a constructor builds or a destructor destroys now.
  Subobject current_part = {};
  // The Construct that does the work of this constructor.
  const Node *delegate = nullptr;
  uint32_t scope = 0;
  Target break_target{}, continue_target{};
  std::vector<SwitchState> switches;
  std::vector<OpaqueValue> opaque_values;
  // For vectorMultiplyAdd(): the factors of each part or element of a vector product, by the op of its address, and the
  // number of uses that the address had when the product was complete.
  struct VectorProduct {
    std::vector<std::pair<OpId, OpId>> factors;
    uint32_t num_uses = 0;
    bool is_negated = false;
  };
  DenseMap<uint32_t, VectorProduct> vector_products;
  // The number of cleanups where each label of the source was placed.
  DenseMap<const Label *, uint32_t> label_cleanups;

  PassInfo result_info;
  QualType result_type;
  // Of a thunk that is a copy of the function.
  Adjustment object_adjustment = {}, result_adjustment = {};
  // The object for a result that is not one value.
  OpId result_slot = OpId::None;
  LabelId return_label = LabelId::None;
  OwnedVec<Incoming> returned;
  unsigned num_returns = 0;
  // Of the last return.
  uint32_t return_loc = 0;
  // Attachment::loc of new ops.
  uint32_t loc = 0;

  // Of f.resume: its slots are there if they outlive a suspension.
  CoroutineFrame *frame = nullptr;
  OpId frame_pointer = OpId::None;
  // A flag of the function that calls f.resume first and waits for a suspension, or null.
  OpId owner = OpId::None;
  // Where the coroutine goes on, by the number that is in the frame: resumed if that is even, destroyed if it is odd.
  std::vector<LabelId> suspensions;
  // By the same number without the last bit: the block that returns from f.resume, or None.
  std::vector<BlockId> suspending_blocks;
  // Slots on the stack that moveSlotsToFrame() may move.
  std::vector<OpId> movable_slots;
  bool is_initial_suspend = false, is_final_suspend = false;
  // Before co_await promise.final_suspend().
  Target body_end{};

  // Function.cpp
  struct Passed {
    const Variable *variable;
    QualType type;
    PassInfo info;
    uint32_t first_arg;
  };
  // Creates the arguments for the signature of the function.
  std::vector<Passed> addArguments();
  void enterFirstBlock();
  void finishBlocks();
  void prologue();
  void limitExceptions();
  void addParameter(const Variable &v, QualType type, const PassInfo &pass, uint32_t first_arg);
  void epilogue();
  void connectBlocks();

  OpId append(Opcode opc, TypeId type, unsigned flags, std::initializer_list<OpId> operands, uint32_t extra = 0) {
    return append(opc, type, flags, std::span(operands.begin(), operands.size()), extra);
  }
  OpId append(Opcode opc, TypeId type, unsigned flags, std::span<const OpId> operands, uint32_t extra = 0);
  LabelId newLabel() { return labels.push({}); }
  void setSuccessors(std::span<const LabelId> targets);
  void branch(LabelId to);
  void branch(OpId condition, LabelId if_true, LabelId if_false, Likelihood likelihood = Likelihood::Unknown);
  // Continues at `label`. `is_forced`: a jump to it may follow.
  void place(LabelId label, bool is_forced = false);
  void unreachable();
  // Expressions need a block even if nothing reaches it.
  void requireBlock();
  void leaveDeadBlock();
  OpId phi(TypeId type, std::span<const Incoming> values);
  OpId fail(std::string_view reason, TypeId type);
  OpId fail(std::string_view reason) { return fail(reason, l.i32); }

  void moveTo(SourceLoc to) {
    if (l.debug && to)
      loc = l.locationId(to, scopeEntry(scope));
  }
  // The number of a scope in ModuleInfo::debug_entries, or 0 without debug info.
  uint32_t function_entry = 0;
  uint32_t scopeEntry(uint32_t s) const { return function_entry ? l.debug->scopeEntry(s) : 0; }
  // Says that `v` is in its slot for the whole function.
  void recordVariable(const Variable &v);
  std::optional<uint64_t> offsetInVariable(const Variable &v, NodeId id) const;
  // The ops belong to a node until the end of the scope.
  class AtNode {
    FunctionLowering &fl;
    uint32_t outer;

  public:
    AtNode(FunctionLowering &fl, SourceLoc to) : fl(fl), outer(fl.loc) { fl.moveTo(to); }
    AtNode(const AtNode &) = delete;
    ~AtNode() { fl.loc = outer; }
  };

  // Values.cpp
  OpId integer(TypeId type, uint64_t v);
  OpId longInteger(int64_t v) { return integer(l.i64, v); }
  OpId constant(unsigned __int128 bits, QualType type);
  OpId poison(TypeId type) { return f.getConst(Opcode::ConstPoison, type, 0); }
  OpId symbolAddress(uint32_t symbol, int64_t offset = 0);
  OpId entityAddress(const Entity &e, bool is_direct = false);
  OpId newSlot(TypeId type, uint32_t align);
  // Never in the frame of a coroutine: it has no value after a suspension.
  OpId newStackSlot(TypeId type, uint32_t align);
  TypeId slotType(QualType type);
  // For the stack protector.
  OpId markArray(OpId slot, QualType type);
  OpId newSlot(QualType type);
  OpId slotOf(const Variable &v);
  // For -ftrivial-auto-var-init=.
  bool isFilled(const Variable &v) const {
    return l.options.initial_byte && !v.is_constexpr && !v.attrs.is_uninitialized;
  }
  bool isBypassed(const Variable &v) const { return v.is_bypassed || body.has_jump_into_block; }
  bool usesVariable(NodeId value, const Variable &v) const;
  uint32_t alignOfSlot(const Variable &v) const;
  OpId materialize(Address a);
  OpId pointerOffset(OpId base, int64_t offset) { return materialize({base, offset}); }
  // Integer arithmetic; folds constants.
  OpId arithmetic(Opcode opc, OpId a, OpId b, unsigned flags = 0);
  OpId compare(unsigned predicate, OpId a, OpId b);
  OpId compare(Pred predicate, OpId a, OpId b) { return compare(unsigned(predicate), a, b); }
  OpId widen(OpId v);
  // `is_signaling`: with #pragma STDC FENV_ACCESS, a quiet NaN raises FE_INVALID.
  OpId compareFloat(unsigned predicate, OpId a, OpId b, bool is_signaling = false);
  OpId loadValue(TypeId type, OpId address, uint32_t align, bool is_volatile = false, uint32_t tag = 0);
  void storeValue(OpId v, OpId address, uint32_t align, bool is_volatile = false, uint32_t tag = 0);
  OpId load(const Place &p);
  void store(const Place &p, OpId v);
  ComplexValue loadComplex(const Place &p);
  void storeComplex(const Place &p, ComplexValue v);
  OpId loadBitField(const Place &p);
  // Returns what the field has afterwards.
  OpId storeBitField(const Place &p, OpId v);
  uint32_t aliasTag(const Place &p);
  bool mayAlias(NodeId id) const;
  uint32_t alignOfMember(NodeId id) const;
  Place part(const Place &p, QualType type, uint64_t offset);
  Place temporary(QualType type);
  // The same without an end.
  Place permanentSlot(QualType type);
  Place resultPlace();
  void moveMemory(Intrinsic kind, OpId to, OpId from, OpId size, uint32_t to_align, uint32_t from_align,
                  bool is_volatile = false);
  void copyMemory(OpId to, OpId from, uint64_t size, uint32_t to_align, uint32_t from_align, bool is_volatile = false);
  // Appends the call, or inserts it before the op `before`.
  void setMemory(OpId to, OpId byte, OpId size, uint32_t align, bool is_volatile = false, OpId before = OpId::None);
  uint64_t dataSizeOf(QualType type) const;
  uint64_t writableSizeOf(const Place &p) const;
  void copyObject(const Place &to, const Place &from);
  OpId intrinsic(Intrinsic kind, TypeId type, std::vector<OpId> args, bool has_effect = false, AtomicInfo atomic = {},
                 uint32_t assembly = ~0u);
  OpId elementwiseBuiltin(const hir::Node &n, std::span<const hir::NodeId> args);
  OpId bitCast(OpId v, TypeId to);
  OpId toMemoryType(OpId v, QualType type);
  OpId fromMemoryType(OpId v, QualType type);
  // Of an operation or from memory => the value of the _BitInt: its bits, extended to the register. Other types: `v`.
  OpId extend(OpId v, QualType type) { return type->isBitInt() ? extendBitInt(v, type) : v; }
  OpId extendBitInt(OpId v, QualType type);
  OpId extract(OpId aggregate, uint32_t i, TypeId type);
  OpId structOf(TypeId type, std::span<const OpId> fields);
  OpId pair(TypeId type, OpId a, OpId b) { return structOf(type, std::array{a, b}); }

  // Expressions.cpp
  // Of a type that is neither a record nor complex.
  OpId scalar(NodeId n);
  Address pointer(NodeId n);
  Place lvalue(NodeId n);
  // Where a record is that an expression gives; it may be the object itself.
  Place aggregate(NodeId n);
  void aggregateInto(NodeId n, const Place &to);
  ComplexValue complex(NodeId n);
  ComplexValue complexOrReal(NodeId n);
  void discard(NodeId n);
  OpId condition(NodeId n);
  void branchOn(NodeId n, LabelId if_true, LabelId if_false, Likelihood likelihood = Likelihood::Unknown);
  OpId isNotZero(OpId v, QualType type);
  OpId cast(OpId v, QualType from, QualType to);
  ComplexValue castComplex(ComplexValue v, QualType from, QualType to);
  OpId binary(const Node &n);
  OpId signedArithmetic(Opcode opc, OpId a, OpId b, QualType type);
  OpId binary(NodeKind op, OpId a, OpId b, QualType type, bool can_wrap = false);
  bool canFuse(QualType type) const;
  OpId multiplyAdd(OpId a, OpId b, bool is_sub);
  const VectorProduct *unusedProduct(OpId v) const;
  OpId vectorMultiply(OpId a, OpId b, QualType type);
  OpId vectorMultiplyAdd(OpId a, OpId b, QualType type, bool is_sub);
  OpId comparison(const Node &n);
  OpId vectorComparison(const Node &n);
  // The masks are elements of the type, too.
  OpId lesserOrGreater(bool is_min, OpId a, OpId b);
  OpId compareFloatVectors(unsigned predicate, OpId a, OpId b, QualType type);
  OpId negate(OpId v, QualType type);
  OpId makeVector(QualType type, const std::function<OpId(uint64_t)> &element);
  // Of 16 bytes, for operators on whole vectors. None if they have to compute each element on its own. On arm64, the
  // elements of a vector of 8 bytes are the first ones of its only part, and the others are undefined.
  std::optional<TypeId> vectorPartType(QualType type);
  TypeId storedPartType(QualType type);
  OpId resizeVector(OpId v, TypeId to, uint32_t count, uint32_t num_used);
  // `compute` gets the offset of a part, as vectorPart does.
  OpId makeVectorOfParts(QualType type, const std::function<OpId(uint64_t)> &compute);
  OpId vectorPart(OpId v, QualType type, uint64_t offset);
  // A vector of the type `part` with copies of `v`.
  OpId splat(OpId v, TypeId part);
  OpId shuffle(OpId a, OpId b, QualType from, QualType to, const std::function<uint32_t(uint64_t)> &index);
  void neonAccess(const Node &n, std::span<const NodeId> args);
  OpId neonTable(const Node &n, std::span<const NodeId> args);
  OpId shiftElements(Opcode opc, OpId v, QualType type, OpId n);
  Place vectorPlace(OpId v, QualType type);
  OpId vectorElement(OpId v, QualType type, uint64_t i);
  ComplexValue complexBinary(const Node &n);
  ComplexValue complexLibrary(std::string_view operation, ComplexValue a, ComplexValue b, QualType element);
  // `object`: gets where the object is.
  ComplexValue assign(const Node &n, Place *object = nullptr);
  ComplexValue update(const Node &n, Place *object = nullptr);
  OpId atomicLoop(TypeId type, OpId address, const std::function<OpId(OpId)> &update);
  std::pair<OpId, OpId> atomicLoop(QualType type, OpId address, const std::function<OpId(OpId)> &update);
  ComplexValue atomicUpdate(const Node &n, const Place &p);
  ComplexValue value(NodeId n);
  void initialize(const Place &to, NodeId init);
  void initializeTemporary(const Node &n, const Place &to);
  bool hasAllElements(const Node &list);
  bool isConstantInit(NodeId n) const;
  void initializeList(const Place &to, const Node &list);
  const OpaqueValue &opaque(NodeId n);
  // Calls `fn` for the arms of a conditional expression and joins what it returns.
  template <class Fn> ComplexValue select(const Node &n, Fn fn);
  // Lowers the block of a statement expression, and its value before the end of the block.
  template <class Fn> void statementExpression(const Node &n, Fn fn);

  // Calls.cpp
  struct PassedArgs {
    SmallVector<OpId, 8> values;
    SmallVector<Param, 8> params;
    // Of the objects that the callee destroys: the cleanups up to the call.
    SmallVector<size_t, 2> cleanups;
    // One is an object in the frame of the caller.
    bool has_object = false;
  };
  void pushUntilCall(QualType type, const Address &address, PassedArgs &out);
  // `is_variable`: it belongs to the "..." of the function.
  void passArgument(NodeId n, bool is_variable, ArgRegs &regs, PassedArgs &out);
  // Returns the size of out.params behind the argument with the number `num_params`, or 0 if there are fewer.
  size_t passArguments(std::span<const NodeId> source, size_t num_params, ArgRegs &regs, PassedArgs &out);
  void passParts(const Place &from, const PassInfo &pass, PassedArgs &out);
  TypeId partInMemory(const PassInfo &pass, unsigned i, uint64_t size);
  bool isLargerThan(const PassInfo &pass, uint64_t size);
  // Part `i` of an object as the value of its register.
  OpId loadPart(const Place &from, const PassInfo &pass, unsigned i);
  void storePart(OpId v, const PassInfo &pass, unsigned i, const Place &to);
  struct Callee {
    // Without the object.
    QualType type;
    // Null if it is not known.
    const Function *function = nullptr;
    OpId address = OpId::None;
    // The arguments that are not in the source, or None.
    OpId object = OpId::None, vtt = OpId::None;
    // An assignment: the arguments are evaluated from the last to the first, and the object after them.
    const Node *assignment = nullptr;
    // The attribute musttail.
    bool must_tail = false;
  };
  void setObject(const Node &call, Callee &callee);
  // Returns the result as a value, or stores it to `to`.
  OpId call(Callee callee, std::span<const NodeId> args, QualType result, const Place *to);
  OpId call(const Node &n, const Place *to, bool must_tail = false);
  PassInfo classifyResultOf(const Node &n) const;
  Place callForObject(const Node &n, const Place *to);
  OpId vaArg(const Node &n);
  OpId nextArgument(OpId list, QualType type, uint64_t align, const PassInfo &pass);
  void storeParts(OpId v, const PassInfo &pass, const Place &to);
  // `is_pure`: it neither reads nor writes memory.
  OpId libraryCall(std::string_view name, TypeId result, std::span<const OpId> args, bool is_pure = true);

  // A call that goes to the cleanups if an exception comes back.
  OpId callOrInvoke(TypeId type, std::span<const OpId> operands, CallInfo info);
  // Of a function of the runtime library or one with only pointers and integers.
  OpId simpleCall(OpId callee, TypeId result, std::initializer_list<OpId> args, bool may_unwind);
  OpId simpleCall(uint32_t symbol, TypeId result, std::initializer_list<OpId> args, bool may_unwind) {
    return simpleCall(symbolAddress(symbol), result, args, may_unwind);
  }
  OpId runtimeCall(std::string_view name, TypeId result, std::initializer_list<OpId> args, bool may_unwind = false) {
    return simpleCall(l.librarySymbol(name), result, args, may_unwind);
  }

  // Exceptions.cpp
  size_t innermostUnwinding(size_t count) const;
  LabelId unwindLabel();
  LabelId dispatchOf(size_t count);
  void landingPad(LabelId label, size_t count, bool catches_all = false);
  void emitUnwinding(Cleanup c);
  void terminate();
  // The clause of a landing pad for Body::thrown.
  OpId filterClause();
  void runCleanup(const Cleanup &c);
  Cleanup &pushCleanup(Cleanup c);
  // The object in the slot lives from here to the end of the scope or full-expression.
  void markLifetime(OpId slot, uint32_t call);
  void beginLifetime(OpId slot);
  void pushDestroy(QualType type, Address address, bool is_normal, const Variable *variable = nullptr);
  OpId pushDestroyElements(QualType element, OpId begin, OpId count);
  // Its object is complete, or belongs to something else now.
  void deactivate(size_t index);
  // Runs those from `num_kept` on and removes them.
  void popCleanups(size_t num_kept);
  OpId activeFlag(bool is_active);
  bool enterHandlers(Cleanup c);
  void tryBlock(NodeId n);
  OpId beginCatch(OpId exception, bool may_unwind);
  void beginHandler(const Node &handler);
  void throwException(const Node &n);
  // Calls `fn` for the expression and destroys its temporaries.
  template <class Fn> void fullExpression(const Node &n, Fn fn) {
    const BlockId outer_block = std::exchange(conditional_block, BlockId::None);
    const size_t count = cleanups.size();
    const uint32_t outer_before =
        std::exchange(num_before_expression, std::min(num_before_expression, uint32_t(count)));
    std::vector<Cleanup> outer_extended = std::exchange(extended, {});
    fn(n.a);
    leaveDeadBlock();
    popCleanups(count);
    requireBlock();
    keepExtended();
    extended = std::move(outer_extended);
    conditional_block = outer_block;
    num_before_expression = outer_before;
  }
  void keepExtended();
  // Whether something can leave an expression before its end.
  bool canLeaveExpressions() const { return l.options.exceptions || body.has_statement_expression || frame; }

  // Classes.cpp
  static bool needsDestructor(QualType t);
  OpId tablePointer(OpId object);
  Address virtualBaseAddress(Address object, const Record &r, const Record &base);
  bool isCompleteObject(NodeId n) const;
  Place baseOf(const Node &n);
  Place partOfThis(const Node &n, Subobject &base);
  OpId partOfVTT(Subobject part);
  void setTablePointers();
  void construct(const Node &n, const Place &to);
  void nullMemberPointers(const Place &to, QualType type, bool is_base = false);
  void fillArray(const Place &to, OpId first, OpId count, NodeId value, NodeId index, OpId done = OpId::None,
                 uint64_t num_before = 0);
  void fill(const Node &n, const Place &to);
  void callDestructor(const Record &r, OpId object, Variant variant, Subobject part = {});
  void destroy(QualType type, Address address, Variant variant, Subobject part = {});
  void destroyElements(QualType element, OpId begin, OpId count);
  void callVirtualDestructor(const Function &destructor, OpId object, Variant variant);
  void initializePart(const Node &n);
  void destroyPartLater(const Node &n);
  void guardedInit(const Node &n);
  void registerDestructor(const Variable &v);
  void destroyNode(const Node &n);
  OpId allocate(const Function &function, OpId bytes, uint32_t align, std::span<const NodeId> placement,
                PassedArgs &out);
  OpId newObject(const Node &n);
  void deleteObject(const Node &n);
  Cleanup freeing(const Function &function, unsigned flags, OpId pointer, OpId size, uint32_t align);
  // Calls a destroying operator delete for the object of class `r`, which may be derived from that of the function.
  void callDestroyingDelete(const Function &function, unsigned flags, OpId object, const Record &r);
  OpId dynamicCast(const Node &n);
  Place typeInfoOf(const Node &n);
  OpId methodAddress(NodeId pointer, OpId &object);
  void memberConstant(const Node &n, const Place &to);
  OpId adjustPointer(const Node &n);
  void threeWay(const Node &n, const Place &to);
  Address adjusted(Address pointer, Adjustment a, bool is_result);
  OpId adjustResult(OpId v, Adjustment a);

  // Builtins.cpp
  OpId builtin(const Node &n);
  OpId productOverflow(OpId a, OpId b, TypeId type, bool is_signed);
  OpId mixedOverflow(Builtin id, std::span<const NodeId> args, QualType to);
  OpId overflowBuiltin(const Node &n, std::span<const NodeId> args);
  OpId atomicBuiltin(const Node &n, std::span<const NodeId> args);
  OpId atomicFunction(Builtin function, std::span<const OpId> args);
  OpId atomicInMemory(const Node &n, std::span<const NodeId> args);
  OpId atomicLoad(TypeId type, OpId address, uint32_t order);
  void withOrder(Intrinsic id, std::initializer_list<OpId> operands, OpId order);
  void atomicStore(OpId v, OpId address, OpId order);
  OpId atomicExchange(OpId address, OpId v);
  OpId wideAtomicFunction(Builtin function, OpId address, std::initializer_list<OpId> rest);
  OpId compareExchange(OpId address, OpId expected, OpId desired, OpId &is_equal);
  OpId isFPClass(OpId v, QualType type, unsigned classes);
  OpId signBit(OpId v, QualType type);
  OpId quietBit(OpId v, QualType type);
  OpId reverseBits(OpId v);
  OpId select(OpId condition, OpId a, OpId b) { return append(Opcode::Select, f[a].type, 0, {condition, a, b}); }

  // Statements.cpp
  void statement(NodeId n);
  // The statements of a Block in a scope of its own; returns what leaveBlock needs.
  struct OuterBlock {
    uint32_t scope, num_cleanups;
    // Of the block inside.
    SourceLoc end_loc;
  };
  OuterBlock enterBlock(const Node &n);
  void leaveBlock(OuterBlock outer);
  void declareObjects(const Variable &v, OpId size, NodeId value);
  void declare(const Node &n);
  bool isFinite(NodeId condition) const;
  bool isEmpty(NodeId statement) const;
  void loop(const Node &n);
  void forLoop(NodeId id);
  void loopBody(const Node &n);
  void switchOn(const Node &n);
  void jump(Target t);
  // The number of cleanups that stay open for a jump to the label.
  uint32_t numKept(const Label &label);
  void gotoLabel(const Label &label);
  LabelId labelOf(const Label &label);
  void indirectGoto(const Node &n);
  OpId evaluateResult(NodeId n);
  void leaveFunction(OpId result, bool keeps_result = false);
  void returnValue(const Node &n);
  void returnCall(const Node &call);
  void leaveScopes(size_t num_kept, bool is_return = false, bool keeps_result = false);
  // The alignment of the block of InlineAsm. Without SSE, no operand is a vector, and the kernel aligns its stack to 8.
  uint32_t asmAlign() const { return l.options.no_sse ? 8 : 16; }
  OpId newAsmBlock(size_t num_operands);
  void endAsmBlock(OpId block);
  TypeId typeInRegister(const InlineAsm::Operand &o, uint32_t size);
  // What the text does besides reading and writing registers.
  struct AsmEffects {
    bool is_volatile = true, clobbers_memory = true;
    // Of its memory operands.
    bool reads = false, writes = false;
  };
  void callAssembly(InlineAsm a, std::vector<OpId> args, const AsmEffects &effects);
  void assembly(std::string_view text, OpId address, uint32_t size, std::vector<std::string> clobbers = {});
  SmallVector<OpId> assembly(std::string_view text, std::vector<InlineAsm::Operand> operands,
                             std::span<const OpId> inputs, std::span<const TypeId> outputs);
  void assembly(const AsmStatement &s);

  // StrictFloats.cpp
  bool hasStrict(TypeId type);
  OpId strictCompare(unsigned predicate, OpId a, OpId b, bool is_signaling);
  OpId strictFloat(Opcode opc, TypeId type, std::span<const OpId> v);

  // Coroutines.cpp
  OpId slotInFrame(CoroutineFrame::Slot slot);
  OpId addressInFrame(CoroutineFrame::Slot slot);
  OpId newFrameSlot(uint64_t bytes, uint32_t align);
  void moveSlotsToFrame();
  void enterWithFrame();
  void returnNothing();
  void resumeInstead(OpId next);
  void suspend(const AwaitInfo &a);
  void returnToOwner(LabelId end);
  template <class Fn> void await(const Node &n, Fn fn);
  OpId awaitScalar(const Node &n);
  ComplexValue awaitComplex(const Node &n);
  Place awaitPlace(const Node &n);
  void awaitInto(const Node &n, const Place &to);
  void awaitNothing(const Node &n);
  void spillAcrossSuspensions();
  template <class Fn> void catchUnhandled(Fn fn);
  void startCoroutine(const CoroutineFrame &in);

public:
  FunctionLowering(Lowering &l, const Function &fn, const Body &body, Variant variant, FunctionInfo &info, Func &f)
      : l(l), m(l.m), fn(fn), body(body), info(info), f(f), variant(variant) {}
  void run(const CoroutineFrame *coroutine = nullptr);
  void runResume(CoroutineFrame &out);
  void runDestroy(const CoroutineFrame &in);
  void runThunk(Adjustment object, Adjustment result);
  void runCopy(Adjustment object, Adjustment result);
  void runDeletingDestructor();
  void runArrayDestructor(QualType array);
  void runExitRegistration();
  void runNoopCoroutine();
  void runThreadWrapper(const Variable &v, uint32_t initializer, bool is_known);
};
} // namespace lamvil::hir
