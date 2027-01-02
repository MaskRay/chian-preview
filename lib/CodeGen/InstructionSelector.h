//===- InstructionSelector.h - Instruction selection for -O2 ----*- C++ -*-===//
// Blocks are walked against the control flow, and the ops of a block from the
// last to the first one, so that all users of an op are known before it: an op
// is only compiled if it has an effect or a user asked for its register. A user
// that computes an op itself, as part of an address, a compare or a memory
// operand, does not ask.
//
// Integers of 2 to 32 bits are in 32-bit registers, whose bits above the type
// are not known. An i1 is 0 or 1 in all bits of its class.
#pragma once

#include "CodeGen/ABI.h"
#include "CodeGen/BranchWeights.h"
#include "CodeGen/MachineIR.h"
#include <algorithm>
#include <optional>
#include <string>

namespace lamvil {
class InstructionSelector : protected ABITable {
public:
  virtual ~InstructionSelector() = default;
  // Selects instructions for function number `i` of the module. Returns why it
  // cannot, or an empty string.
  std::string select(const Func &f, uint32_t i, MFunction &out);

protected:
  struct Traits {
    // Of an i1.
    RegClass bool_class;
    // Copies 32 bits and clears those above them.
    MOpcode move32;
    // Of a symbol.
    MOpcode call;
    Reg first_arg;
    // What a landing pad gets.
    Reg exception, selector;
    // Returns the address that an sret argument has, or NoReg.
    Reg sret_result;
    // The integer arguments that leave a register for the address of a tail call, without those in the next ones.
    unsigned max_tail_call_args;
    // By register. The address of a tail call cannot be in them.
    uint64_t callee_saved;
    // Registers of one value.
    unsigned max_parts;
    // Those that a function with the attribute ms_abi must not change, besides `callee_saved`.
    std::span<const Reg> ms_callee_saved{};
  };
  InstructionSelector(ModuleInfo &m, const Traits &traits)
      : ABITable(m, /*has_vectors=*/true, traits.max_parts), traits(traits) {}

  //===--------------------------------------------------------------------===//
  // Values
  //===--------------------------------------------------------------------===//

  using ABITable::typeOf;
  const ValueTy &typeOf(OpId v) { return typeOf((*f)[v].type); }
  // The type of `v`, which must be a scalar, or the function fails.
  PartTy scalarTy(OpId v);
  bool isWide(OpId v) { return m.types[(*f)[v].type].kind == TypeKind::WideInt; }
  RegClass classOf(PartTy ty) const;

  struct Part {
    OpId v;
    unsigned part;
  };
  // The op that computes a part of `v`, behind those that only name it. Clears
  // `is_only_use` if any of them has another user.
  Part resolve(OpId v, unsigned part = 0, bool *is_only_use = nullptr);
  // The op whose first part is `v`, or `v` if there is none.
  OpId opOf(OpId v, bool *is_only_use = nullptr) {
    Part x = resolve(v, 0, is_only_use);
    return x.part ? v : x.v;
  }
  // The register of a part of `v`, which is compiled later.
  MReg reg(OpId v, unsigned part = 0);
  // The low `size` bytes of `r`.
  MOperand low(MReg r, unsigned size);
  // `v` extended to 32 or 64 bits.
  virtual MReg extend(OpId v, bool is_signed, unsigned bits) = 0;
  virtual MReg extend(MReg r, PartTy from, bool is_signed, unsigned bits) = 0;
  // Whether the bits above the type of `v` are zero in its register.
  bool isZeroExtended(OpId v);
  // Whether the register of `v`, an i1, holds 0 or 1 even if `v` is poison, which a trunc nuw of another number is.
  bool isZeroOrOne(OpId v, unsigned depth = 2) const;
  bool isNonNegative(OpId v);
  std::optional<uint64_t> constInt(OpId v);
  // Of an integer with two parts: the lower one.
  std::optional<uint64_t> lowConstInt(OpId v);
  uint32_t frameIndex(OpId v) const { return out->frame_index[v]; }
  bool isFrameObject(OpId v) const { return uint32_t(v) < out->frame_index.size() && frameIndex(v) != ~0u; }
  // Makes `r`, which this op has just computed, a part of its result.
  void define(OpId op, MReg r, unsigned part = 0);
  bool isRequested(OpId op) const {
    const uint32_t *first = &value_regs[indexOf(op, 0)];
    return std::any_of(first, first + traits.max_parts, [](uint32_t r) { return r; });
  }
  // The register that `op` has to define. It is a new one if nobody asked.
  MReg result(OpId op, unsigned part = 0);

  // By 2 * op + part; 0 if no user asked for it.
  OwnedVec<uint32_t> value_regs;
  size_t indexOf(OpId v, unsigned part) const { return size_t(traits.max_parts) * uint32_t(v) + part; }
  MReg &regOf(OpId v, unsigned part = 0) { return value_regs[indexOf(v, part)]; }
  // Constants and addresses get registers in each block, in front of the group
  // that uses them first.
  struct Rematerialized {
    OpId v;
    unsigned part;
    MReg reg;
    uint32_t group;
  };
  OwnedVec<Rematerialized> remats;
  // Index in remats for a register of value_regs that is there.
  OwnedVec<uint32_t> remat_index;
  virtual void rematerialize(const Rematerialized &x) = 0;

  //===--------------------------------------------------------------------===//
  // Instructions
  //===--------------------------------------------------------------------===//

  MReg newReg(RegClass c) { return first_virtual + out->vregs.push(c); }
  RegClass classOf(MReg r) const { return out->vregs[r - first_virtual]; }
  static MOperand definition(MReg r) { return {.kind = MOperand::Def, .index = r}; }
  static MOperand use(MReg r, SubReg sub = SubReg::None) { return {.kind = MOperand::Use, .sub = sub, .index = r}; }
  // The part of a register that a value of class `c` is in.
  static SubReg subOf(RegClass c) {
    return c == RegClass::GR8 ? SubReg::Low8 : c == RegClass::GR32 ? SubReg::Low32 : SubReg::None;
  }
  static MOperand imm(int64_t v) { return {.kind = MOperand::Imm, .imm = v}; }
  static MOperand block(uint32_t b) { return {.kind = MOperand::Block, .index = b}; }
  static MOperand symbol(uint32_t s) { return {.kind = MOperand::Symbol, .index = s}; }
  MOperand mem(const MMem &a) { return {.kind = MOperand::Mem, .index = out->mems.push(a)}; }
  void emit(MOpcode opc, std::span<const MOperand> operands);
  void emit(MOpcode opc, std::initializer_list<MOperand> operands) {
    emit(opc, std::span(operands.begin(), operands.size()));
  }
  // The opcode `n` places after `opc` in the table.
  static MOpcode at(MOpcode opc, unsigned n) { return MOpcode(unsigned(opc) + n); }
  static unsigned log2Of(unsigned size) { return std::countr_zero(size); }
  // Defines a new register with `opc`.
  MReg make(RegClass c, MOpcode opc, std::initializer_list<MOperand> uses);
  void copy(MReg to, MOperand from) { emit(MOpcode::COPY, {definition(to), from}); }
  virtual MReg intConstant(uint64_t v, bool is64) = 0;
  MReg zeroExtend32(MReg r);
  // Its upper half is not known.
  MReg anyExtend32(MReg r);

  //===--------------------------------------------------------------------===//
  // Memory
  //===--------------------------------------------------------------------===//

  // Whether all users of the GEP `op` access memory at it or add a constant, so that each can compute it at no cost.
  bool isOnlyAddress(OpId op);
  MMem constantMem(uint64_t lo, uint64_t hi, uint8_t size);
  static MMem frameMem(uint32_t object, int32_t disp, uint32_t size) {
    return {.base_kind = MMem::Frame, .base = object, .disp = disp, .align = 3, .size = size};
  }
  static MMem offsetMem(MMem a, int64_t offset, uint32_t size) {
    a.disp += offset, a.size = size;
    a.align = std::min<unsigned>(a.align, offset ? std::countr_zero(uint64_t(offset)) : a.align);
    return a;
  }
  uint32_t frameObject(uint64_t size, unsigned align);
  // Calls `visit(offset, size)` for the accesses that cover `size` bytes. The
  // last two may overlap.
  template <class F> void forEachChunk(uint64_t size, F visit) const {
    const uint64_t widest = m.no_sse ? 8 : 16;
    for (uint64_t offset = 0; offset != size;) {
      uint64_t left = size - offset, n = left >= widest ? widest : std::bit_floor(left);
      if (n != left && n < widest && size >= 2 * n && offset) {
        // One access to the end instead of two or more.
        n = std::bit_ceil(left);
        visit(size - n, n);
        return;
      }
      visit(offset, n);
      offset += n;
    }
  }
  // Whether `v` is a load that the current group can do instead.
  bool foldsLoad(OpId v);
  // Which operand of the FAdd `op` is a product that one instruction may compute with the sum, or none.
  std::optional<unsigned> fusedOperand(OpId op) const;

  //===--------------------------------------------------------------------===//
  // Operations
  //===--------------------------------------------------------------------===//

  // A condition in the flags: a code of the target, or a combination of two.
  // Inverting one flips its lowest bit.
  struct Cond {
    enum CombineTy : uint8_t { One, Or, And } combine = One;
    uint8_t cc = 0, cc2 = 0;
    Cond() = default;
    template <class CC>
    Cond(CombineTy combine, CC cc, CC cc2 = CC()) : combine(combine), cc(uint8_t(cc)), cc2(uint8_t(cc2)) {}
  };
  static Cond invert(Cond c);
  // Sets the flags for the i1 `v`.
  virtual Cond condition(OpId v) = 0;
  virtual Cond compare(OpId op) = 0;
  // Compiles compare `op` as a part of `root`.
  Cond compareForUser(OpId op);
  OpId incrementOf(OpId v, Pred p, uint64_t &c);
  // Whether `op` is an overflow intrinsic that selectOverflow() can compile.
  bool isOverflow(OpId op);
  // Returns the condition that says whether it overflows.
  virtual Cond selectOverflow(OpId op) = 0;
  // The flags of an overflow intrinsic at its only user in the block.
  std::optional<Cond> overflowCondition(OpId v);
  OpId skipCountMask(OpId n, unsigned bits);
  // `value` is None if there is none.
  struct Rotation {
    OpId value = OpId::None, count = OpId::None;
    bool is_left = true;
  };
  // The rotation that the `or` of two shifts of a value of `bits` bits makes up.
  Rotation matchRotation(OpId op, unsigned bits);
  // Sets the i1 `r`.
  virtual void setCC(MReg r, Cond c) = 0;

  // Of 32 or 64 bits: `l` `opc` `r`, a sum or difference; `x` shifted right by
  // `n`; the bits of `mask`, which are contiguous; and `x` * `by`.
  virtual MReg arithmetic(Opcode opc, MReg l, MReg r, bool is64) = 0;
  virtual MReg shift(Opcode opc, MReg x, unsigned n, bool is64) = 0;
  virtual MReg maskBits(MReg x, uint64_t mask, bool is64) = 0;
  virtual MReg multiply(MReg x, int64_t by, bool is64) = 0;
  // x - y * by.
  virtual MReg subtractProduct(MReg x, MReg y, int64_t by, bool is64) {
    return arithmetic(Opcode::Sub, x, multiply(y, by, is64), is64);
  }
  // x + (y >> n), of unsigned numbers.
  virtual MReg addShifted(MReg x, MReg y, unsigned n, bool is64) {
    return arithmetic(Opcode::Add, x, shift(Opcode::LShr, y, n, is64), is64);
  }
  // `x`, plus 2^n - 1 if it is negative.
  virtual MReg addToNegative(MReg x, unsigned n, bool is64) {
    const unsigned bits = is64 ? 64 : 32;
    return addShifted(x, n == 1 ? x : shift(Opcode::AShr, x, bits - 1, is64), bits - n, is64);
  }
  // x % 2^n, of signed numbers.
  virtual MReg signedRemainder(MReg x, unsigned n, bool is64) {
    return arithmetic(Opcode::Sub, x, maskBits(addToNegative(x, n, is64), uint64_t(-1) << n, is64), is64);
  }
  // The 64 bits of the product of `x`, which has 32, and `by`.
  virtual MReg mulWide(MReg x, uint32_t by, bool is_signed) = 0;
  // The upper 64 bits of the product of 64-bit numbers.
  virtual MReg mulHigh(MReg x, uint64_t by, bool is_signed) = 0;
  MReg divideBy(MReg x, uint64_t divisor, bool is_signed, bool is64);
  void selectDivision(OpId op, PartTy ty);
  // Of numbers of type `ty`, by a register. Part 1 of the result is the other one
  // of quotient and remainder, if someone asked for it.
  virtual void selectDivisionBy(OpId op, OpId divisor, PartTy ty, bool is_signed, bool is_rem) = 0;

  virtual void selectOp(OpId op) = 0;
  // Comes before the block is selected, which is from its end.
  virtual void beginBlock(BlockId) {}
  virtual void selectIntrinsic(OpId op, const CallInfo &call, std::span<const OpId> args) = 0;

  void selectCall(OpId op);
  bool isTailCall(OpId call, OpId ret);
  void selectReturn(OpId op);
  virtual void lowerCall(const Signature &s, std::span<const OpId> args, OpId callee, uint32_t library, OpId op,
                         bool is_vararg, uint32_t pad, bool is_tail) = 0;
  // Calls _Unwind_Resume.
  void selectResume(MReg exception);
  void selectLandingPad(OpId op);
  void callLibrary(std::string_view name, std::span<const OpId> args, OpId op, TypeId result);
  void callMath(std::string_view name, std::span<const OpId> args, OpId op);

  //===--------------------------------------------------------------------===//
  // Vectors of 128 bits
  //===--------------------------------------------------------------------===//

  struct Bits128 {
    uint64_t lo, hi;
  };
  bool isVector128(OpId v) const {
    const TypeInfo &type = m.types[(*f)[v].type];
    return type.kind == TypeKind::Vector && type.bits == 128;
  }
  // In bytes, or 0 if `v` is no vector.
  unsigned elementSize(OpId v) const;
  bool isFloatVector(OpId v) const;
  // The bytes of the 128-bit vector `part` of `v` if they are known.
  std::optional<Bits128> vectorConstant(OpId v, unsigned part = 0);
  std::optional<uint64_t> splatInt(OpId v) const;
  // The number that all elements of `v` copy, or None.
  OpId splatScalar(OpId v) const;
  // Whether the shuffle `v` takes the elements 0, 2, 4 ... of its operands.
  bool isEvenElements(OpId v) const;

  //===--------------------------------------------------------------------===//
  // Control flow
  //===--------------------------------------------------------------------===//

  void selectBlock(BlockId b);
  void selectTerminator(OpId op);
  // `a && b` or `a || b`, or None if a bit is something else.
  struct Logic {
    OpId a = OpId::None, b = OpId::None;
    bool is_and = false;
  };
  Logic logicOf(OpId v);
  // Where a branch goes: a block of the function, or a new one for the rest of the condition.
  struct Way {
    uint32_t block;
    BlockId to;
    uint32_t weight;
  };
  void selectBranch(OpId cond, uint32_t from, Way t, Way e);
  void selectSwitch(OpId op);
  // Of a switch: compares `r` with `v`, subtracts `v` from it, tests bit number
  // `bit` of `mask`, and jumps to the entry `index` of a table.
  virtual Cond compareInt(MReg r, int64_t v, bool is64, Pred p) = 0;
  virtual MReg subtractInt(MReg r, int64_t v, bool is64) = 0;
  virtual Cond testBit(uint64_t mask, MReg bit, bool is64) = 0;
  virtual void jumpToTable(uint32_t table, MReg index) = 0;
  virtual void selectArguments() = 0;
  // Whether the alloca `op` of the entry block has a size that is not constant.
  bool isDynamicAlloca(OpId op) const {
    return (*f)[op].numOperands() && (*f)[f->operand(op, 0)].opc != Opcode::ConstInt;
  }
  // The debug records of `list` come in front of the last group.
  void addRecords(uint32_t list);
  void requestPhiInputs(BlockId b);
  void emitPhis(BlockId b);
  void finish();
  uint32_t padFor(BlockId unwind);
  // Starts the block `b`, to which the next instructions belong.
  void startBlock(uint32_t b);
  void endBlock();
  uint32_t addBlock() { return out->blocks.push({}); }
  // The edges from a block come one after the other.
  void addSucc(uint32_t from, uint32_t to, uint32_t weight);
  // An edge from a block of the machine to one of the IR.
  void addEdge(uint32_t from, BlockId to, uint32_t weight);
  void jumpIf(Cond c, uint32_t to);
  void jump(uint32_t to) { emit(MOpcode::JMP_1, {block(to)}); }

  void fail(const char *reason) {
    if (failure.empty())
      failure = reason;
  }
  // The address of the frame record of the function for 0, else that of its caller and so on. A record is the address
  // of the next one, then the return address. `load` loads 8 bytes.
  std::optional<MMem> frameRecord(OpId depth, MOpcode load);
  // For an intrinsic that the target does not select.
  void failIntrinsic(Intrinsic kind);
  void failType(const char *reason, TypeId t);
  bool failed() const { return !failure.empty(); }

  // The instructions of the op that is being compiled, or a slice of insts that
  // belongs to another block than the current one of the IR.
  struct Group {
    uint32_t first, count;
  };
  OwnedVec<Group> groups;
  uint32_t current_group = 0;
  // Lists of debug records, the last one of the block first.
  struct RecordList {
    uint32_t list, group;
  };
  OwnedVec<RecordList> record_lists;
  struct Body {
    uint32_t first = 0, count = 0;
  };
  // Indices of instructions of each block, without the phis.
  OwnedVec<Body> bodies;
  OwnedVec<uint32_t> body_insts;
  // Slices of the blocks that a block of the IR needs beyond its own.
  OwnedVec<Body> extra_blocks;
  uint32_t started_block = 0, started_at = 0;

  // Incoming edges of blocks as lists.
  struct Edge {
    uint32_t from;
    BlockId source;
    uint32_t next;
  };
  OwnedVec<Edge> edges;
  OwnedVec<uint32_t, BlockId> first_edge;
  struct PhiInput {
    BlockId source;
    MReg reg;
    uint32_t next;
  };
  OwnedVec<PhiInput> phi_inputs;
  // By 2 * op + part.
  OwnedVec<uint32_t> first_phi_input;

  const Traits traits;
  const Func *f = nullptr;
  const FunctionInfo *info = nullptr;
  MFunction *out = nullptr;
  std::string failure;
  Signature sig;
  BranchWeights weights;
  Temp temp;
  Vec<BlockId> rpo;
  // The block of the machine that begins a block, ~0 if it is not reached.
  OwnedVec<uint32_t, BlockId> block_of;
  OwnedVec<uint32_t, BlockId> pad_index;
  // Number of ops in front of an op in its block that may write memory.
  OwnedVec<uint32_t, OpId> epoch;
  // 1: isOnlyAddress, 2: not. 0: not known.
  OwnedVec<uint8_t, OpId> address_only;
  // The division in the same block that also computes the result of an op.
  OwnedVec<OpId, OpId> division_of;
  // Ops that a user compiled at its place.
  OwnedVec<bool, OpId> is_done;
  // The op that is being compiled.
  OpId root = OpId::None;
  // Greater than 0 while compiling an op that others compile, too.
  unsigned num_shared = 0;
  bool has_freeze = false;
  uint32_t loc = 0;
  OpId sret_arg = OpId::None;
  struct Copy {
    Reg to;
    MReg from;
  };
  // The registers that only a function with the attribute ms_abi must not change, and where they are between its entry
  // and its returns.
  OwnedVec<Copy> kept;
};
} // namespace lamvil
