//===- Emit.h - From allocated MIR to code ----------------------*- C++ -*-===//
#pragma once

#include "Machine/Analysis.h"
#include "Machine/Layout.h"
#include "Machine/ValueLog.h"

namespace lamvil::mir {
class Emitter {
public:
  virtual ~Emitter() = default;
  // Encodes the allocated function. Returns why it cannot, or an empty string.
  std::string run();

protected:
  struct Traits {
    RegUnits callee_saved;
    PhysReg flags;
    // Of the stack pointer in a function with a frame, if it makes no call.
    uint32_t frame_align;
    // Whether loops start at multiples of 16 or 32 bytes.
    bool aligns_loops;
    const RegisterMoves &moves;
    // The number that the code generator has for a register.
    Reg (*number)(PhysReg);
    // Whether `op` sets a register to `constant`, without regard to the bits above a scalar.
    bool (*get_constant)(const Operation &op, uint64_t &constant);
    // The instruction that computes an address.
    MOpcode address;
    // If `op` adds only a constant to a register, sets `addend` and returns that operand, otherwise null.
    const Operand *(*get_base)(const Operation &op, int64_t &addend);
  };
  Emitter(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info, FunctionCode &out,
          CodeBuffer &buffer, const Traits &traits)
      : in(in), f(f), cfg(cfg), info(info), out(out), traits(traits), buffer(buffer), frame_align(traits.frame_align),
        values(f, cfg, traits.moves, traits.callee_saved, traits.number, traits.get_base) {}

  static constexpr uint8_t always = 16;
  struct Branch {
    uint32_t offset;
    // Of the target, or `always`.
    uint8_t condition = 0;
    // Without a target.
    uint8_t alignment = 0;
    bool is_long = false;
    // A label.
    uint32_t to = 0;
    // The bytes of code in front that it replaces, from `offset` on.
    uint32_t num_replaced = 0;
    // Of a condition that the flags do not hold, the instruction.
    uint32_t word = 0;
    // It is from inline assembly: the code behind is reached if the jump is patched at run time.
    bool may_be_patched = false;
  };

  // Chooses which of the registers in `used` to save. Returns the bytes between
  // the arguments and the objects.
  virtual uint32_t chooseSaved(const RegUnits &used) = 0;
  virtual void emitPrologue() = 0;
  // `returns`: the function returns behind it.
  virtual void emitEpilogue(bool returns) = 0;
  // The code from here on is reached with or without the frame, whatever the
  // code in front has.
  virtual void setCFA(bool in_frame) = 0;
  // False for inline assembly without a call, which needs no alignment of the stack.
  virtual bool isCall(const Operation &) const { return true; }
  // Allows indirect jumps to lead to this place, if ModuleInfo::tracksBranches().
  virtual void markJumpTarget() {}
  // Writes what is in front of the prologue.
  virtual void emitEntry() {}
  // Adds `size` to the stack pointer.
  virtual void moveStackPointer(int64_t size) = 0;
  virtual void emit(const Operation &op) = 0;
  virtual void prepareBlock(Block &) {}
  // `op`, and with it `next` if one instruction does both, which moves next_op on.
  virtual void emitNext(const Operation &op, const Operation &) { emit(op); }
  // `op`: a RET.
  virtual void emitReturn(const Operation &op) = 0;
  // A return or a tail call, behind the epilogue.
  virtual void emitExit(const Operation &op) = 0;
  // Goes to `taken` or `other`; `next` is the block behind this one.
  virtual void emitConditional(Operation &op, Block &taken, Block &other, Block *next) = 0;
  virtual uint32_t branchSize(const Branch &b) const = 0;
  // Whether `b`, which is not long, can go `distance` bytes on from its end.
  virtual bool reaches(const Branch &b, int32_t distance) const = 0;
  virtual void writeBranch(const Branch &b, int32_t distance) = 0;
  // Appends instructions of `size` bytes that do nothing, if the target aligns loops.
  virtual void appendNops(uint32_t) {}

  // The frame.
  void findFrameUses();
  void placeObjects();
  void findSaveBlock();
  bool hasFrame(const Block &b) const { return save_block && cfg.dominators.dominates(save_block, &b); }
  bool leavesFrame(const Block &b) const;
  uint32_t outgoingSize(const Block &b) const;
  // The number that fixups have for the jump table of `b`.
  uint32_t tableSymbol(const Block &b);
  // With allocas, makes room for the arguments of a call if `op` stores the first.
  void makeOutgoing(const Operation &op);

  // Blocks.
  void findForwards();
  uint32_t padFor(const Block &pad);
  void emitBlock(Block &b, Block *next, uint8_t alignment);
  void emitTerminator(Block &b, Block *next);
  bool onlyReturns(const Block &b) const;
  bool isUnreached(const Block &b, ArrayRef<Block *> behind) const;
  void findSharedEpilogues();
  void jump(Block &to, Block *next) {
    if (&to != next && onlyReturns(to))
      emitReturn(*to.operations.back());
    else if (&to != next)
      branch(always, to);
  }
  void branch(uint8_t condition, Block &to) { branchTo(condition, to.number); }
  void branchTo(uint8_t condition, uint32_t label);
  void place(uint32_t label) {
    labels.push(label);
    begins[label] = buffer.offset();
  }
  // The epilogue in front of a jump to `b`, which has no frame.
  uint32_t epilogueLabel(const Block &b) const { return f.getNumBlockNumbers() + b.number; }
  void placeAsmLabels(std::span<const uint32_t> addresses);
  void finishCode();

  // Blocks that end alike.
  struct Tail;
  void addTail(const Block &b, const Block *next, size_t first_branch, size_t first_unit);
  uint64_t hashUnit(uint32_t begin, uint32_t end) const;
  bool isSameUnit(uint32_t a, uint32_t b, uint32_t size, bool starts_block) const;
  void mergeTails();
  void mergeTailLocs();
  void findInlinedCallEntries();
  void skipJumps();

  // Where variables are.
  void arrangeValueEvents();
  std::optional<int64_t> frameAddress(OpId v) const;
  std::optional<ValuePlace> resultOf(const Operation &op) const;

  // Instructions.
  void event(CodeEvent::KindTy kind, int32_t value = 0, uint8_t reg = 0) {
    out.events.push({buffer.offset(), kind, reg, value});
  }
  void setLoc(const Operation &op) {
    if (op.loc && op.loc != loc) {
      loc = op.loc;
      event(CodeEvent::Loc, loc);
    }
  }

  const MFunction &in;
  MIFunction &f;
  const CFGInfo &cfg;
  const FunctionInfo &info;
  FunctionCode &out;
  const Traits traits;
  // By operations, without what calls change.
  RegUnits used_registers;
  // That of the encoder.
  CodeBuffer &buffer;
  std::string failure;

  // By Block::Number: whether it needs the frame, but for its objects.
  OwnedVec<bool> uses_frame, uses_objects;
  bool has_calls = false, has_frame_pointer = false, has_red_zone = false;
  // Calls or inline assembly can write below the stack pointer.
  bool may_push = false;
  // By StackObject::Id.
  OwnedVec<StackObject *> objects;
  OwnedVec<double> object_uses;
  OwnedVec<int32_t> object_offsets;
  uint32_t outgoing_size = 0, frame_align;
  bool saves_registers = false;
  // The bytes of what is above the objects.
  uint32_t above = 0;
  // Between the saved registers and the arguments of calls.
  uint32_t frame_size = 0;
  // Whether the objects are at a known distance from the arguments.
  bool has_known_frame = true;
  Block *save_block = nullptr;
  bool flags_live_across_blocks = false;
  // By Block::number: whether the flags are live out of the block.
  OwnedVec<bool> has_live_out_flags;

  ValueLog values;

  // By Block::Number.
  OwnedVec<Block *> forwards;
  std::vector<SmallVector<std::pair<uint32_t, uint32_t>, 1>> pads_at;
  OwnedVec<uint32_t> table_of;
  OwnedVec<const Block *> tables;
  // What the call before left between the stack pointer and the allocas.
  OwnedVec<uint32_t> outgoing_before;

  // By Block::Number: of the blocks that leave the frame for it, the one with
  // the epilogue that the colder ones jump to.
  OwnedVec<const Block *> epilogue_owner;

  // Of the current block.
  Block *current = nullptr;
  size_t next_op = 0;
  bool in_frame = false;
  uint32_t outgoing = 0, loc = 0;

  // A byte in the buffer stands for each branch until its size is known, and for
  // the padding in front of a block.
  uint32_t sizeAt(const Branch &b, uint32_t address) const {
    return b.alignment ? -address & (b.alignment - 1) : branchSize(b);
  }
  Layout layout;
  OwnedVec<Branch> branches;
  // Block::Number or epilogueLabel(), in the order of the code.
  OwnedVec<uint32_t> labels;
  // By label.
  OwnedVec<uint32_t> begins;

  // Labels of asm goto that are blocks.
  struct AsmLabel {
    // In AsmExtras::labels.
    uint32_t label;
    // A label.
    uint32_t to;
  };
  OwnedVec<AsmLabel> asm_labels;

  // Where the code of each operation begins.
  OwnedVec<uint32_t> units;
  // The end of a block that only goes to `to`.
  struct Tail {
    const Block *block;
    uint32_t to, first_unit, end_unit, end;
    // In `branches`, or none if the code falls through.
    uint32_t branch;
    // Its label can lead elsewhere if none of its code is left.
    bool is_movable, was_reached, is_cold;
    // Of the last units, the last one first.
    uint32_t first_number = 0, num_numbers = 0;
    // Has the last `num_shared` units for this one.
    const Tail *host = nullptr;
    uint32_t num_shared = 0;
  };
  OwnedVec<Tail> tails;
  // A block that is only the jump `branch`.
  struct JumpBlock {
    uint32_t label, branch;
    bool was_reached;
  };
  OwnedVec<JumpBlock> jump_blocks;
  // The inlined calls with code in several blocks, and the number of the block where each begins. Sorted by block.
  struct InlinedCallEntry {
    uint32_t block, call;
    auto operator<=>(const InlinedCallEntry &) const = default;
  };
  OwnedVec<InlinedCallEntry> inlined_call_entries;
  // Whether the code so far continues in the next block. The caller goes into the first one.
  bool falls_through = true;
};
} // namespace lamvil::mir
