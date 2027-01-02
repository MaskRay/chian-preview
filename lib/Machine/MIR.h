//===- MIR.h - Machine instructions as a graph ------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// Functions of blocks with arguments and operations on values in registers.
// The order of memory accesses is a value too, the state.
#pragma once

#include "CodeGen/MachineIR.h"
#include "Machine/Registers.h"
#include <optional>

namespace lamvil::mir {
class Block;
class BlockEdge;
class MIFunction;
class Operand;
class Operation;
struct OperationName;
struct Property;
struct StackObject;
class Value;

// A growable array of trivially destructible elements in an arena.
template <typename T> class ArenaVector {
  T *data = nullptr;
  unsigned num_elements = 0;
  unsigned capacity = 0;

  void grow(Arena &a) {
    unsigned new_capacity = capacity ? capacity * 2 : 2;
    T *new_data = static_cast<T *>(a.allocate(new_capacity * sizeof(T), alignof(T)));
    if (num_elements)
      std::memcpy(static_cast<void *>(new_data), data, num_elements * sizeof(T));
    data = new_data;
    capacity = new_capacity;
  }

public:
  using iterator = T *;
  T *begin() const { return data; }
  T *end() const { return data + num_elements; }
  unsigned size() const { return num_elements; }
  bool empty() const { return num_elements == 0; }
  T &operator[](unsigned i) const {
    assert(i < num_elements);
    return data[i];
  }
  T &front() const { return (*this)[0]; }
  T &back() const { return (*this)[num_elements - 1]; }
  operator ArrayRef<T>() const { return ArrayRef<T>(data, num_elements); }

  void push_back(Arena &a, T v) { insert(a, num_elements, v); }
  void insert(Arena &a, unsigned i, T v) {
    assert(i <= num_elements);
    if (num_elements == capacity)
      grow(a);
    std::memmove(static_cast<void *>(data + i + 1), data + i, (num_elements - i) * sizeof(T));
    data[i] = v;
    ++num_elements;
  }
  void erase(unsigned i) {
    assert(i < num_elements);
    std::memmove(static_cast<void *>(data + i), data + i + 1, (num_elements - i - 1) * sizeof(T));
    --num_elements;
  }
  void truncate(unsigned new_size) {
    assert(new_size <= num_elements);
    num_elements = new_size;
  }
  void clear() { num_elements = 0; }
};

// What a value is, or what an operand requires of the value it reads.
//
// A register-class result names its class and, once allocated, its register; a
// fixed result names its register. A value of a subregister index is only
// those bits of its register. Operands name the class or register they read,
// and for a class optionally the larger class whose register the instruction
// reads around the value's.
struct Constraint {
  enum KindTy : uint8_t {
    None,
    State,
    RegClass,
    FixedReg,
  };
  KindTy kind = None;
  uint8_t sub_reg = sub_none;
  uint8_t reg_class = 0;
  // The assigned, fixed or expected register, 0 for none.
  PhysReg reg = 0;
  // For a result the operand it is tied to, for an operand the result.
  int16_t tied_to = -1;

  constexpr Constraint() = default;
  static constexpr Constraint state() {
    Constraint c;
    c.kind = State;
    return c;
  }
  static constexpr Constraint regClass(unsigned reg_class, unsigned sub_reg = 0) {
    Constraint c;
    c.kind = RegClass;
    c.reg_class = reg_class;
    c.sub_reg = sub_reg;
    return c;
  }
  static constexpr Constraint fixedReg(unsigned reg, unsigned sub_reg = 0) {
    Constraint c;
    c.kind = FixedReg;
    c.reg = reg;
    c.sub_reg = sub_reg;
    return c;
  }

  bool isState() const { return kind == State; }
  bool isRegister() const { return kind == RegClass || kind == FixedReg; }
  // The base allocation of a value, without a use's subregister selector.
  unsigned assignedReg() const { return isRegister() ? reg : 0; }
};

class ValueProducer {
public:
  enum KindTy : uint8_t { BlockKind, OperationKind };

private:
  KindTy kind;

protected:
  MIFunction &fn;
  ValueProducer(KindTy kind, MIFunction &fn) : kind(kind), fn(fn) {}

public:
  KindTy getKind() const { return kind; }
  MIFunction &getFunction() const { return fn; }
};

class Value {
  friend class Operand;
  Operand *use_head = nullptr;
  Operand *use_tail = nullptr;
  unsigned num_uses = 0;

public:
  // Unique among the values the function ever had, and dense.
  const unsigned id;
  ValueProducer *owner;
  // The position in the owner's arguments or results.
  unsigned number;
  Constraint type;
  // 32 or 64 if MIRBuilder knows that a value in a fixed vector register is a scalar of that width, or else 0.
  uint8_t scalar_bits = 0;

  Value(unsigned id, ValueProducer *owner, unsigned number, Constraint type)
      : id(id), owner(owner), number(number), type(type) {}

  class use_iterator {
    Operand *o;

  public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = Operand;
    using difference_type = ptrdiff_t;
    using pointer = Operand *;
    using reference = Operand &;
    explicit use_iterator(Operand *o = nullptr) : o(o) {}
    Operand &operator*() const { return *o; }
    inline use_iterator &operator++();
    use_iterator operator++(int) {
      use_iterator copy = *this;
      ++*this;
      return copy;
    }
    bool operator==(const use_iterator &rhs) const { return o == rhs.o; }
  };
  IteratorRange<use_iterator> uses() const { return {use_iterator(use_head), use_iterator(nullptr)}; }
  bool hasUses() const { return num_uses != 0; }
  unsigned getNumUses() const { return num_uses; }
  Operand *getSingleUse() const { return num_uses == 1 ? use_head : nullptr; }
  // Have every use read New instead; they follow the uses New has.
  void replaceAllUsesWith(Value &fresh);

  // The defining operation, or null for a block argument.
  inline Operation *getDefiningOperation() const;
  // The defining block, or null for a result of a detached operation.
  inline Block *getBlock() const;
};

// An input of an operation or a value an edge passes; null if unresolved.
class Operand {
  friend class Value;
  Value *v = nullptr;
  Operand *prev_use = nullptr;
  Operand *next_use = nullptr;
  Operation *op = nullptr;
  BlockEdge *edge = nullptr;

public:
  unsigned number;
  // Operands of operations only.
  Constraint c;
  // Whether nothing in the block reads the value behind this operand; valid
  // while allocation walks the block.
  bool last_use = false;

  Operand(Operation *op, unsigned number, Constraint c) : op(op), number(number), c(c) {}
  Operand(BlockEdge *edge, unsigned number) : edge(edge), number(number) {}

  Value *get() const { return v; }
  void set(Value *fresh);
  // Null for an edge operand.
  Operation *getOperation() const { return op; }
  // Null for an operand of an operation.
  BlockEdge *getEdge() const { return edge; }
  // The block that reads the value: of the operation, or the edge's source.
  inline Block *getReaderBlock() const;
};

inline Value::use_iterator &Value::use_iterator::operator++() {
  o = o->next_use;
  return *this;
}

// A CFG edge, linked in the outs of its source and the ins of its destination.
// Its operands are the values of the destination's arguments.
class BlockEdge {
public:
  Block *source;
  Block *dest;
  ArenaVector<Operand *> operands;

  BlockEdge(Block *source, Block *dest) : source(source), dest(dest) {}
  Operand &addOperand(Value *v = nullptr);
};

// What MIR records about a block as a whole.
struct BlockProperties {
  bool landing_pad = false;
  // Index in MFunction::pads of a landing pad.
  uint32_t pad_number = 0;
  bool has_probabilities = false;
  bool has_jump_table = false;
  // One numerator over 2^31 per outgoing edge.
  ArrayRef<uint32_t> probabilities;
  // Outgoing edge indices, by table position.
  ArrayRef<unsigned> jump_table;
};

class Block : public ValueProducer {
  static Block *getSource(BlockEdge *e) { return e->source; }
  static Block *getDest(BlockEdge *e) { return e->dest; }

public:
  // Unique among the blocks the function ever had.
  const unsigned number;
  ArenaVector<BlockEdge *> ins;
  ArenaVector<BlockEdge *> outs;
  ArenaVector<Value *> arguments;
  // Without meaning before scheduling, except that a terminator is last.
  ArenaVector<Operation *> operations;
  BlockProperties props;

  Block(MIFunction &fn, unsigned number) : ValueProducer(BlockKind, fn), number(number) {}
  static bool classof(const ValueProducer *p) { return p->getKind() == BlockKind; }

  // One per edge: a block is repeated for parallel edges.
  auto predecessors() const { return std::views::transform(ArrayRef<BlockEdge *>(ins), getSource); }
  auto successors() const { return std::views::transform(ArrayRef<BlockEdge *>(outs), getDest); }

  Operation *getTerminator() const;
  Value &addArgument(Constraint type);
  BlockEdge &addSuccessor(Block &dest);
};

class Operation : public ValueProducer {
public:
  // Unique among the operations the function ever had, and dense.
  const unsigned id;
  const OperationName *name;
  // Null while detached.
  Block *parent = nullptr;
  ArenaVector<Operand *> operands;
  ArenaVector<Value *> results;
  // One per field of the opcode's properties, see OperationName::Fields.
  Property *props = nullptr;
  // Attachment::loc, or 0 for that of the operation in front.
  uint32_t loc = 0;
  // Index in MIFunction::records of those in front of the operation, plus 1, or 0. Only one that has an effect or ends
  // its block has any: none of those pass each other.
  uint32_t records = 0;
  Operation(MIFunction &fn, unsigned id, const OperationName *name)
      : ValueProducer(OperationKind, fn), id(id), name(name) {}
  static bool classof(const ValueProducer *p) { return p->getKind() == OperationKind; }

  inline bool hasTrait(unsigned trait) const;
  Operand &addOperand(Constraint c, Value *v = nullptr);
  Value &addResult(Constraint type);
};

inline Operation *Value::getDefiningOperation() const { return dyn_cast<Operation>(owner); }

inline Block *Value::getBlock() const {
  if (auto *b = dyn_cast<Block>(owner))
    return b;
  return cast<Operation>(owner)->parent;
}

inline Block *Operand::getReaderBlock() const { return op ? op->parent : edge->source; }

// Insert the detached New in front of before.
void insertBefore(Operation &before, Operation &fresh);
// Put the detached New into b, in front of its terminator.
void insertAtEnd(Block &b, Operation &fresh);
// Move op into b, in front of its terminator.
void moveToEnd(Operation &op, Block &b);
// Give fresh, which does what op did, the location and the debug records of op.
void takePlace(Operation &fresh, Operation &op);
// Take op, whose results nothing reads, out of its block and the use lists of
// what it reads. It is detached for good: Parent stays null.
void removeOperation(Operation &op);
// Drop arg from its block with the operand that feeds it on every incoming
// edge. Its uses stay: the caller owes them another value.
void removeBlockArgument(Value &arg);
// Take the arguments of b that remove holds for off, with what the edges pass
// them. Nothing may read them.
void removeBlockArguments(Block &b, function_ref<bool(const Value &)> remove);

namespace Trait {
enum : unsigned {
  Terminator = 1 << 0,
  // Not removed when its results are unused.
  Keep = 1 << 1,
  // Overwrites the registers of its `clobbers` property.
  Clobbers = 1 << 2,
  Call = 1 << 3,
  // Without a scheduled position; kept at the start of its block.
  Unscheduled = 1 << 4,
  // Ordered like any operation, but emits no instruction.
  NoCode = 1 << 5,
  // Two executions may give different results: never merged or copied.
  Distinct = 1 << 6,
  Rematerializable = 1 << 7,
  AsCheapAsMove = 1 << 8,
  SideEffects = 1 << 9,
  MayLoad = 1 << 10,
  MayStore = 1 << 11,
  // Takes longer to repeat than its result does to reload.
  SlowerThanReload = 1 << 12,
  // Reads the operands of a register class also after it has overwritten the registers of its `clobbers`.
  ReadsAfterClobbers = 1 << 13,
  // Of an extension beyond the baseline, so that the processor may lack it where the operation's block does not run:
  // it is not moved out of that block.
  Extension = 1 << 14,
};
} // namespace Trait

// How an opcode uses the ordered outgoing edges of its block.
enum class ControlFlow : uint8_t {
  None,
  // One edge, the jump destination.
  Jump,
  // One or more possible successors and no fallthrough.
  Indirect,
  // Two edges, taken and not taken; emission may invert the condition.
  Conditional,
  // As Conditional, but the instruction and its taken target stay.
  ConditionalFixed,
  // One edge, carrying values to the function's exit block.
  Exit,
  // No edges: control does not continue.
  NoReturn,
  // A call that may throw: the return, then the landing pad.
  Invoke,
};

// One operand or result an opcode declares.
struct OperandSpec {
  enum KindTy : uint8_t {
    ReadState,
    WriteState,
    // The state result of an operation that only reads memory.
    AntiDependencyState,
    ReadRegister,
    WriteRegister,
    Immediate,
    ConditionCode,
    // Base and index become operands the address property refers to.
    Address,
    BranchTarget,
    CallTarget,
  };
  KindTy kind = ReadState;
  bool is_fixed_reg = false;
  // The operand or result index, -1 for a property-only operand.
  int8_t index = -1;
  // A register class or, with is_fixed_reg, a register and the part of it.
  uint8_t reg_or_class = 0;
  uint8_t sub_reg = 0;
  // For a result, the operand it is tied to.
  int8_t tied_to = -1;
  // The properties field of an immediate, condition code, address or call
  // target.
  int8_t field = -1;
  // The operand of the MInst this comes from, -1 for an implicit one.
  int8_t mc_operand = -1;
};

enum class PropertyKind : uint8_t {
  Int,
  // A symbol or frame slot with a relocation and an offset.
  ConstantAddress,
  // An immediate that may also be a ConstantAddress.
  IntOrConstantAddress,
  Address,
  ConditionCode,
  // The registers an instance clobbers.
  Clobbers,
  // A register class, or `state`.
  RegClass,
};

struct PropertyField {
  PropertyKind kind;
  // The register class of the base and index of an address.
  uint8_t reg_class = 0;
};

// How the bytes of an instruction follow from its operands.
struct Encoding {
  enum FormTy : uint8_t {
    // Written by the emitter.
    Special,
    Raw,
    // The register is in the low bits of the opcode.
    AddReg,
    // ModRM with the first register as r/m, or with it in the reg field.
    DestReg,
    SrcReg,
    DestMem,
    SrcMem,
    // Digit in the reg field.
    Digit,
    DigitMem,
  };
  FormTy form = Special;
  // 0x66, 0xf2 or 0xf3 in front.
  uint8_t prefix = 0;
  // 1: 0f is in front of the opcode.
  uint8_t map = 0;
  uint8_t byte = 0;
  uint8_t digit_value = 0;
  bool wide = false;
  bool lock = false;
  uint8_t imm_bytes = 0;
  // 16-bit operands of an instruction with the prefix 0xf2 or 0xf3: 0x66 is in front of it.
  bool data16 = false;
  // Whether the instruction has a VEX prefix, and which source register the prefix names, as ModRM has no place for it:
  // none, the first or the last. With a digit it is the result. VexMask: the first, and a byte behind the instruction
  // has the third. Avx*: an instruction of SSE, which has the prefix only if AVX is allowed. With AvxFirst, the first
  // source is then a register of its own instead of the one of the result.
  enum VexTy : uint8_t { NoVex, VexNone, VexFirst, VexLast, VexMask, AvxNone, AvxFirst };
  VexTy vex = NoVex;
};

struct OperationName {
  const char *name;
  MOpcode opcode = MOpcode::NONE;
  unsigned traits = 0;
  ControlFlow shape = ControlFlow::None;
  ArrayRef<OperandSpec> specs = {};
  ArrayRef<PropertyField> fields = {};
  // The opcode that reads the last register source from memory instead.
  MOpcode folded = MOpcode::NONE;
  Encoding enc = {};

  bool hasTrait(unsigned trait) const { return traits & trait; }
  // The first spec of a kind, or null.
  const OperandSpec *findSpec(OperandSpec::KindTy kind) const {
    for (const OperandSpec &s : specs)
      if (s.kind == kind)
        return &s;
    return nullptr;
  }
  // The spec of the result that operand mc_operand of the instruction defines,
  // or of the operand it reads; null if there is none.
  const OperandSpec *findMCOperand(unsigned mc_operand) const {
    for (const OperandSpec &s : specs)
      if (s.mc_operand == int(mc_operand))
        return &s;
    return nullptr;
  }
};
// By MOpcode.
extern const OperationName operations[];
inline const OperationName &getOperation(MOpcode opcode) { return operations[unsigned(opcode)]; }

inline bool Operation::hasTrait(unsigned trait) const { return name->hasTrait(trait); }

inline Operation *Block::getTerminator() const { return operations.empty() ? nullptr : operations.back(); }

// The operations of the generic dialect that selected MIR still has.
namespace GenericOp {
// A state that orders nothing; the function has at most one.
extern const OperationName arbitrary_state;
// Bits nobody chose, the same for every reader: freeze(undef).
extern const OperationName arbitrary;
// The state after all of its state operands.
extern const OperationName state_join;
// The entry state made the state that stack accesses read.
extern const OperationName frame_setup;
} // namespace GenericOp

struct StackObject {
  uint64_t size = 0;
  uint64_t alignment = 1;
  unsigned id = 0;
  bool has_incoming_offset = false;
  bool has_outgoing_offset = false;
  // Made by register allocation for a value.
  bool is_spill_slot = false;
  // Those with a larger one are at higher addresses.
  uint8_t rank = 0;
  // Fixed ABI locations, relative to the entry or the body's stack pointer.
  int64_t incoming_offset = 0;
  int64_t outgoing_offset = 0;
};

struct ConstantAddress {
  enum SymbolKindTy : uint8_t { NoSymbol, Global, Constant, Slot, JumpTable };
  int64_t offset = 0;
  Reloc relocation = Reloc::None;
  SymbolKindTy symbol_kind = NoSymbol;
  // The number of a global in the module or of a constant in the function.
  uint32_t symbol = 0;
  StackObject *object = nullptr;
  // The block that owns the jump table.
  Block *table_block = nullptr;
};

struct AddressMode {
  bool has_address = false;
  ConstantAddress address;
  // Operand indices, -1 for none.
  int base = -1;
  int index = -1;
  // The index is shifted left by this.
  unsigned scale = 0;
  // MMem::extension.
  uint8_t extension = 0;
  Segment segment = Segment::None;
  bool is_volatile = false;
};

// The value of one properties field.
struct Property {
  int64_t integer = 0;
  // An IntOrConstantAddress field holds an address.
  bool is_address = false;
  // Also holds the ConstantAddress of that kind of field.
  AddressMode address;
  unsigned condition_code = 0;
  RegUnits units;
};

namespace FunctionProperty {
enum : unsigned {
  Scheduled = 1 << 0,
  RegistersAssigned = 1 << 1,
  // The frame pointer keeps the caller's value or a frame record.
  FramePointer = 1 << 2,
  // FunctionInfo::optimizes_size
  OptimizesSize = 1 << 3,
  // MFunction::recursive_symbol
  CallsItself = 1 << 4,
};
} // namespace FunctionProperty

// A debug record that comes with an operation.
struct RecordPlace {
  // In Func::allRecords().
  uint32_t record;
  // Value::id of what it names, or ~0.
  uint32_t value;
  // Operation::id of the last operation in front of it in the block before scheduling, and of the last one there that
  // can have records, or ~0. It holds from there on if its value is computed, and not later than at the operation that
  // it comes with.
  uint32_t after, after_effect;
  // Operation::id that no operation built before the block reaches.
  uint32_t first;
  // Whether that value has 32 bits, and those above are zero.
  bool is_zero_extended;
  // Whether the next one belongs to another operation.
  bool is_last = false;
};

class MIFunction {
  unsigned num_block_numbers = 0;
  unsigned num_operation_ids = 0;
  unsigned num_value_ids = 0;

public:
  Arena alloc;
  unsigned properties = 0;
  // Entry first, exit last.
  OwnedVec<Block *> blocks;
  unsigned num_stack_objects = 0;

  // Whether debug records name values. If not, the vectors stay empty.
  bool tracks_values = false;
  OwnedVec<RecordPlace> records;
  // By Value::id: the id of one that is the same wherever both are there, or ~0.
  OwnedVec<uint32_t> twins;

  // By number.
  const char *const *const register_names;

  explicit MIFunction(const char *const *register_names) : register_names(register_names) {}
  MIFunction(const MIFunction &) = delete;

  bool hasProperty(unsigned p) const { return properties & p; }
  Block &getEntry() const { return *blocks[0]; }
  Block &getExit() const { return *blocks[blocks.size() - 1]; }
  // Above every Block::Number.
  unsigned getNumBlockNumbers() const { return num_block_numbers; }
  // Above every Operation::Id.
  unsigned getNumOperationIds() const { return num_operation_ids; }
  // Above every Value::Id.
  unsigned getNumValueIds() const { return num_value_ids; }
  unsigned takeValueId() { return num_value_ids++; }

  // A block that is not in blocks yet.
  Block &createBlock();
  // A detached operation with default properties.
  Operation &createOperation(const OperationName &name);
  // The value v is the same as other.
  void addTwin(const Value &v, const Value &other);
  // The one value that stands for all that are the same as `id`.
  uint32_t leaderOf(uint32_t id) const {
    while (id < twins.size() && twins[id] != ~0u)
      id = twins[id];
    return id;
  }
  // A detached copy of op that reads the same values.
  Operation &cloneOperation(const Operation &op);
  StackObject &createStackObject(uint64_t size, uint64_t alignment);
  template <typename T> ArrayRef<T> copyArray(ArrayRef<T> values) {
    return std::span<const T>(alloc.copy(std::span<const T>(values.data(), values.size())));
  }
};

// Whether v has no register and at most one reader, in its own block.
bool isUncommitted(const Value &v);

// Whether reading v needs nothing of it: the arbitrary_state, or an arbitrary
// with at most one reader, in its own block, and no register, which is never
// live and whose read takes any bits.
inline bool isArbitrary(const Value *v) {
  const Operation *def = v ? v->getDefiningOperation() : nullptr;
  return def && (def->name == &GenericOp::arbitrary_state || (def->name == &GenericOp::arbitrary && isUncommitted(*v)));
}

// Whether v is the state that frame_setup defines. Reading it only says that
// the frame exists: it confines an operation to no block.
bool isFrameReady(const Value *v);
// That state, defined at the start of the entry if f has none yet.
Value &makeFrameState(MIFunction &f);

// The register units op overwrites: its fixed results and what it clobbers.
RegUnits getClobberedUnits(const Operation &op);
// The clobber mask alone: what a value living across op loses.
RegUnits getClobberMask(const Operation &op);

// The operations of each block in the order a dump shows them: that of the
// lists once the function is scheduled, and before that one with every
// operation behind what it reads, the terminator last.
// Put the lists of f into the order of an unscheduled function, with every
// operation behind what it reads: what a pass whose result follows the order
// in which it visits operations starts from, so that it does the same after a
// dump was read back.
void sortIntoDefinitionOrder(MIFunction &f);
// Order the incoming edges of each block by their sources, as the blocks are
// listed, and by their place there: the order that parsing a dump gives.
void sortIncomingEdges(MIFunction &f);

// Put a new block without arguments, listed behind the source, on Edge. Edge
// then leaves the new block, with its operands and its place among the
// incoming edges of its destination, and a new edge has its place among the
// outgoing edges of the source. An uncommitted arbitrary value that only Edge
// reads moves into the new block. The caller adds the terminator.
Block &splitEdge(MIFunction &f, BlockEdge &edge);
// Give each edge that leaves a block with several successors a block of its
// own for the moves of the edge, which ends in jump, unless it can need none:
// its destination has no other predecessor and no argument that allocation
// places. Then put the incoming edges of each block into the order of their
// sources: of edges that run equally often, a join takes the first.
void splitCriticalEdges(MIFunction &f, const OperationName &jump);

// The condition that a branch, conditional move or set tests, or null if op
// tests none.
unsigned *getTestedCondition(Operation &op);

// A detached operation of an LLVM opcode with all its results. Its register
// sources read sources, in the order of its operands; state is the state it
// reads, if it reads one; mode with base and index is its address, if it has
// one. Immediates and conditions are left to the caller.
Operation &buildOperation(MIFunction &f, MOpcode opcode, ArrayRef<Value *> sources, Value *state = nullptr,
                          const AddressMode *mode = nullptr, Value *base = nullptr, Value *index = nullptr);

// The registers that an opcode declares for a result or an operand, as MIR has
// them.
Constraint makeConstraint(const OperandSpec &spec);

// Whether v is what an instruction wrote as 32 bits, which cleared the rest of
// its register. A block argument, the result of a call, or a value that is
// only read as 32 bits need not have.
bool clearsUpperHalf(const Value &v);
} // namespace lamvil::mir
