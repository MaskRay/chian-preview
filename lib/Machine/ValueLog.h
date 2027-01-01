//===- ValueLog.h - Which values the code has where -------------*- C++ -*-===//
#pragma once

#include "CodeGen/VariablePlaces.h"
#include "Machine/Analysis.h"
#include "Machine/TargetRegAlloc.h"

namespace lamvil::mir {
// Writes down where registers and spill slots get the values that debug records name and those that calls pass, block
// by block as the code is made. Does nothing if there are none.
class ValueLog {
  MIFunction &f;
  const CFGInfo &cfg;
  const RegisterMoves &moves;
  const RegUnits callee_saved;
  Reg (*const number)(PhysReg);
  // See Emitter::Traits.
  const Operand *(*const get_base)(const Operation &op, int64_t &addend);

  // By Value::id of the leader of twins.
  struct Name {
    // The op that events name, or a number above all ops if only calls need the value, or None if nothing does.
    OpId op = OpId::None;
    // How many bytes records and calls need.
    uint8_t bytes = 0;
    // An operation that computes it without reading a register, or null.
    const Operation *definition = nullptr;
    // Whether they need more than the 32 bits that a narrow twin has.
    bool is_wide = false;
    // The list of blocks that define a twin.
    uint32_t first_block = ~0u;
    // Block::number of the last one whose code so far defines a twin.
    uint32_t seen_in = ~0u;
  };
  std::vector<Name> names;
  struct BlockLink {
    const Block *block;
    uint32_t next;
  };
  std::vector<BlockLink> block_links;
  // The events of each block while the code is made: `log`, and by Block::number slices of it.
  OwnedVec<ValueEvent> log;
  std::vector<Slice> slices;
  const Block *current = nullptr;
  // The records of the next operation that has any.
  struct Pending {
    const RecordPlace *place;
    uint32_t instance;
    // RecordPlace::after or, if that operation is gone or in another block, the last one before it that is still here.
    uint32_t after;
    bool is_done = false;
  };
  SmallVector<Pending, 8> pending;
  // Records that were logged without a place because their value was not
  // computed yet. The current block may still compute it.
  SmallVector<const RecordPlace *, 8> late;
  size_t next_operation = 0;
  static constexpr uint32_t no_block = 1u << 31;
  // By Operation::id: no_block, Block::number of its block once begin() has seen it, or the complement once its code is
  // there.
  std::vector<uint32_t> block_of;
  const Func *source = nullptr;
  const ModuleInfo *module = nullptr;
  // What belongs behind the code.
  OwnedVec<ValueEvent> without_code;
  bool is_active = false;

  void add(uint32_t offset, ValueEvent::KindTy kind, int32_t place = 0, OpId value = OpId::None) {
    target().push({offset, kind, value, place});
  }
  OwnedVec<ValueEvent> &target() { return current ? log : history.events; }
  // See bytesOfValue().
  uint32_t bytesOfRecord(const RecordPlace &x) const {
    return bytesOfValue(*source, *module, source->allRecords()[x.record]);
  }
  void findCopies();
  const Name *nameOf(const Value &v) const;
  // Whether `v` has all bits of the value `name` that records need.
  static bool isWhole(const Name &name, const Value &v) { return !name.is_wide || v.type.sub_reg == sub_none; }
  // What is passed in a register, or what has the address of the function that is called.
  struct Passed {
    const Value *value;
    Reg reg;
    uint8_t bytes;
    // As Name::is_wide.
    bool is_wide;
    // Whether it is the address; that one comes first.
    bool is_target;
  };
  // The size of the number in the vector register `v`, or 0 if it may be a vector.
  unsigned scalarBits(const Value &v) const;
  void findPassed(const Operation &op, SmallVector<Passed, 8> &passed) const;
  bool isComputed(const Name &name) const;
  bool isComputed(const RecordPlace &x) const { return x.value == ~0u || isComputed(names[f.leaderOf(x.value)]); }
  void findPending();
  // Log the record `x`, without a place if its value is not computed yet.
  void addRecord(const RecordPlace &x, uint32_t offset);
  // Log the records in `pending` that hold already, and those in `late` whose
  // value is computed now.
  void addRecords(uint32_t offset);
  void define(ArrayRef<Value *> values, uint32_t offset);
  std::span<const ValueEvent> eventsOf(const Block &b) const {
    return log.slice(slices[b.number].begin, slices[b.number].size);
  }

public:
  ValueLog(MIFunction &f, const CFGInfo &cfg, const RegisterMoves &moves, RegUnits callee_saved, Reg (*number)(PhysReg),
           const Operand *(*get_base)(const Operation &op, int64_t &addend))
      : f(f), cfg(cfg), moves(moves), callee_saved(callee_saved), number(number), get_base(get_base) {}

  ValueHistory history;
  // Of objects by StackObject::id, from `frame_begin` on, which is relative to the base of the frame. Null if that is
  // not known.
  const std::vector<int32_t> *frame_offsets = nullptr;
  int64_t frame_begin = 0;

  bool isActive() const { return is_active; }
  void start(const MFunction &in);

  // While the code of a block is made.
  void begin(const Block &b, uint32_t offset);
  void before(const Operation &op, uint32_t offset);
  void after(const Operation &op, uint32_t offset);
  // Called between before() and after() for an operation with several
  // instructions, if `r` loses its old value before the last one, as in
  // xorps %xmm0, %xmm0; cvtsi2sd %edi, %xmm0.
  void overwrite(Reg r, uint32_t offset) {
    if (is_active)
      add(offset, ValueEvent::Register, r);
  }
  void leaveFrame(uint32_t offset);
  // Called between before() and after() for a call, or a jump that replaces one, that ends at `offset`.
  void call(const Operation &op, uint32_t offset);
  void end(const Block &b, uint32_t offset);
  void label(uint32_t n, uint32_t offset) {
    if (is_active)
      add(offset, ValueEvent::Label, n);
  }
  void jump(uint32_t n, uint32_t offset) {
    if (is_active)
      add(offset, ValueEvent::Jump, n);
  }
  // A block that has no code, behind all others.
  void addWithoutCode(const Block &b, uint32_t offset);

  // Then the events of each block in the order of the code: all of them,
  void keep(const Block &b) {
    for (const ValueEvent &x : eventsOf(b))
      history.events.push(x);
  }
  // or those up to `offset`, with a jump to the others, which go behind the code. Returns where the block ends.
  uint32_t split(const Block &b, uint32_t offset, uint32_t label);
  // The code at `at` does what `b` does behind `offset`, but with other values: nothing is known of what changes there.
  void forget(const Block &b, uint32_t offset, uint32_t at);
  // The calls of `b` that end behind `from` and not behind `to`.
  void keepCalls(const Block &b, uint32_t from, uint32_t to);
  // Calls `known` with the name of each value that an operation computes without reading a register, and that
  // operation.
  template <typename Fn> void forEachDefinition(Fn known) const {
    for (const Name &name : names)
      if (name.definition)
        known(name.op, *name.definition);
  }
  void endCode(uint32_t offset) { add(offset, ValueEvent::End); }
  // The code has `size` bytes.
  void finish(uint32_t size);
};
} // namespace lamvil::mir
