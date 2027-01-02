//===- DirectCodeGen.h - Code generation in two walks -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// The generator for -O0 and -O1. The first walk over a function counts uses and
// decides what to fold, the second one selects instructions and registers.
//
// * A value used only in its block lives in registers. It gets a frame slot
//   only when its register is needed for something else, until its last use.
// * Any other value is stored to its slot where it is defined. Its registers
//   are then clean copies, which can be dropped without emitting code.
// * An address, a compare, or a load that can be folded into its user is
//   deferred: it emits nothing, and keeps its operands alive.
// * A value that does not fit into two registers is only in its slot.
//
// Lowering code gets registers as RegLocks and never releases a value: the
// uses of the operands of an op are consumed after it is compiled.
//===----------------------------------------------------------------------===//
#pragma once

#include "CodeGen/ABI.h"
#include "CodeGen/VariablePlaces.h"

#include <optional>
#include <string>

namespace lamvil {
class DirectCodeGen : protected ABITable {
public:
  virtual ~DirectCodeGen() = default;
  // Compiles function number `i` of the module. Returns why it cannot, or an
  // empty string. Library functions that it calls become symbols of the module.
  virtual std::string compile(const Func &f, uint32_t i, FunctionCode &out);

protected:
  // Registers with a special meaning.
  struct SpecialRegs {
    // Those for values, in the order in which they are taken. They are
    // caller-saved, so the prologue saves none.
    std::span<const Reg> gp_order, fp_order;
    Reg frame, stack;
    // Of a call through a pointer; not one for arguments.
    Reg callee, preserve_none_callee;
    // Gets the number of floating-point arguments of a variadic call, or NoReg.
    Reg num_fp_args;
    // What a landing pad gets, and _Unwind_Resume.
    Reg exception, selector, resumed;
    // Returns the address that an sret argument has, or NoReg.
    Reg sret_result;
    // Without the frame pointer, in the order in which the compact unwind information of Mach-O has them.
    std::span<const Reg> callee_saved;
    // Besides, in a function with the attribute ms_abi.
    std::span<const Reg> ms_callee_saved{};
  };
  // `buffer` is that of the encoder.
  DirectCodeGen(ModuleInfo &m, CodeBuffer &buffer, const SpecialRegs &regs) : ABITable(m), regs(regs), buffer(buffer) {}

  //===--------------------------------------------------------------------===//
  // Types
  //===--------------------------------------------------------------------===//

  using ABITable::typeOf;
  const ValueTy &typeOf(OpId v) { return typeOf((*f)[v].type); }
  // The type of `v`, which must be a scalar, or the function fails.
  PartTy scalarTy(OpId v);
  bool isWide(OpId v) { return m.types[(*f)[v].type].kind == TypeKind::WideInt; }

  //===--------------------------------------------------------------------===//
  // Registers
  //===--------------------------------------------------------------------===//

  // Keeps a register from being reused. A register that holds no value is free
  // when its last lock is gone.
  class RegLock {
  public:
    RegLock() = default;
    RegLock(RegLock &&other) : c(other.c), r(std::exchange(other.r, Reg(NoReg))) {}
    RegLock &operator=(RegLock &&other) {
      if (this != &other) {
        reset();
        c = other.c;
        r = std::exchange(other.r, Reg(NoReg));
      }
      return *this;
    }
    ~RegLock() { reset(); }
    operator Reg() const { return r; }
    void reset() {
      if (r != NoReg)
        c->unlock(std::exchange(r, Reg(NoReg)));
    }

  private:
    friend class DirectCodeGen;
    RegLock(DirectCodeGen &c, Reg r) : c(&c), r(r) { ++c.locks[r]; }
    DirectCodeGen *c = nullptr;
    Reg r = NoReg;
  };
  // The locks of a call.
  struct LockList {
    RegLock locks[26];
    unsigned count = 0;
    void push(RegLock l) {
      assert(count != std::size(locks));
      locks[count++] = std::move(l);
    }
  };

  static constexpr uint32_t no_owner = ~0u;
  static constexpr unsigned num_regs = 64;
  static uint64_t bit(Reg r) { return uint64_t(1) << r; }
  void unlock(Reg r) {
    if (!--locks[r] && owner[r] == no_owner)
      used &= ~bit(r);
  }
  RegLock take(Reg r);
  std::span<const Reg> regOrder(bool is_fp) const { return is_fp ? regs.fp_order : regs.gp_order; }
  // A register for a temporary or a result. `hint` is taken if it is free.
  RegLock alloc(bool is_fp, Reg hint = NoReg);
  RegLock allocGP(Reg hint = NoReg) { return alloc(false, hint); }
  // Register `r` itself. A value in it moves elsewhere.
  RegLock claim(Reg r);

  // Registers that hold a value or are locked.
  uint64_t used = 0;
  // Registers whose value is also in its slot.
  uint64_t clean = 0;
  // Registers whose bits above the type of their value are zero.
  uint64_t zero_extended = 0;
  uint8_t locks[num_regs] = {};
  // Two times the id of the value, plus the part.
  uint32_t owner[num_regs];

  //===--------------------------------------------------------------------===//
  // Values
  //===--------------------------------------------------------------------===//

  static constexpr int32_t no_slot = INT32_MIN;
  static constexpr uint16_t max_uses = UINT16_MAX;
  struct Value {
    enum KindTy : uint8_t { Normal, Memory, FrameObject, Address, Compare, Load };
    // Frame offset of the slot, 8 bytes per part, or of the frame object.
    int32_t slot = no_slot;
    // Uses to come in layout order. max_uses sticks.
    uint16_t uses = 0;
    Reg reg[2] = {NoReg, NoReg};
    // Register that a call or return wants the value in.
    Reg hint = NoReg;
    // Normal, only in memory, a frame object, or what is deferred.
    KindTy kind = Normal;
    // Used in another block, a phi, or a dynamic alloca.
    bool is_global = false;
    // Whether the slot holds the value, per part. For a global value it does
    // wherever the value may be used.
    uint8_t stored = 0;
  };
  OwnedVec<Value, OpId> values;

  bool isDeferred(OpId v, Value::KindTy k) const { return !isConstant((*f)[v].opc) && values[v].kind == k; }
  bool isNormal(OpId v) const { return isDeferred(v, Value::Normal); }
  void bind(OpId v, unsigned part, Reg r);
  void detach(Reg r);
  void evict(Reg r);
  void dropRegisters();
  void consume(OpId v);
  // Consumes the operands of `op` now rather than after it is compiled.
  void consumeOperands(OpId op);

  // The register holding a part of `v`, which the caller must not change. The
  // upper bits of a narrow integer are undefined and may be changed.
  RegLock use(OpId v, unsigned part = 0);
  // A register holding a part of `v`, which the caller may change.
  RegLock useMut(OpId v, unsigned part = 0, Reg hint = NoReg);
  // Register `r` holding a part of `v`, which the caller may change.
  RegLock useIn(OpId v, unsigned part, Reg r);
  // The slot of a part of `v` if it is in no register, so that it can be read
  // as a memory operand; otherwise no_slot.
  int32_t slotOnly(OpId v, unsigned part = 0);
  // A register holding the scalar `v` extended to 64 bits, which the caller may
  // change.
  RegLock useExt(OpId v, PartTy ty, bool is_signed, Reg hint = NoReg);
  // Defines a part of `op` as the content of `r`, a register from alloc, claim
  // or useMut.
  void define(OpId op, RegLock r, bool is_zext = false, unsigned part = 0);
  void readInto(Reg r, OpId v, unsigned part);
  void constantInto(Reg r, OpId c, unsigned part);
  int32_t slotFor(OpId v, unsigned part = 0);
  Reg hint(OpId op) const { return values[op].hint; }

  //===--------------------------------------------------------------------===//
  // Memory
  //===--------------------------------------------------------------------===//

  struct Addr {
    Mem mem;
    RegLock base, index;
    explicit Addr(const Mem &mem = {}) : mem(mem) {}
    static Addr reg(RegLock r) {
      Addr a(Mem{.base = r});
      a.base = std::move(r);
      return a;
    }
    Mem at(int64_t offset) const {
      Mem m = mem;
      m.disp += offset;
      return m;
    }
  };
  // Of the frame, whose top is at offset 0, and of the arguments of a call.
  Addr frame(int32_t offset) const { return Addr(Mem{.base = regs.frame, .disp = offset}); }
  Addr stack(int64_t offset) const { return Addr(Mem{.base = regs.stack, .disp = offset}); }
  int32_t allocFrame(uint64_t size, uint64_t align);
  // The operand to access `p`, or to compute it with lea.
  Addr address(OpId p);
  virtual Addr symbolAddress(uint32_t symbol, int64_t offset) = 0;
  // The address of a value in memory. It must not be written to.
  Addr valueAddress(OpId v);
  // The bits above the type are zero.
  virtual void load(Reg r, PartTy ty, const Mem &a) = 0;
  // Extends an integer of 1, 2 or 4 bytes to 64 bits.
  virtual void loadSigned(Reg r, PartTy ty, const Mem &a) = 0;
  virtual void store(Reg r, PartTy ty, const Mem &a) = 0;
  // Returns false if the constant needs a register.
  virtual bool storeImm(int64_t imm, PartTy ty, const Mem &a) = 0;
  virtual void lea(Reg dst, const Mem &a) = 0;
  void copyMemory(const Addr &dst, const Addr &src, uint64_t size);
  void fillMemory(const Addr &dst, uint8_t byte, uint64_t size);
  // The value `v` to or from memory.
  void storeValue(OpId v, const Addr &a, int64_t offset = 0);
  void loadValue(OpId op, const Addr &a, int64_t offset = 0);

  //===--------------------------------------------------------------------===//
  // Code
  //===--------------------------------------------------------------------===//

  static constexpr uint32_t no_pad = ~0u;
  // Whether the function calls one of preserve_none, or has inline assembly that changes a callee-saved register.
  bool clobbersCalleeSaved() const;
  // One bit for each register that `a` changes, without those that are never allocated.
  virtual uint64_t asmClobbers(const InlineAsm &a) const = 0;
  // The locks are for the time in which the code of `a` is made.
  std::vector<RegLock> claimForAsm(const InlineAsm &a);
  // The prologue saves regs.callee_saved at the top of the frame.
  bool saves_registers = false;
  // The frame offset of regs.ms_callee_saved, 16 bytes for each.
  int32_t ms_save = 0;
  template <class F> void forEachKeptByMS(F access);
  uint32_t offset() const { return buffer.offset(); }
  void event(CodeEvent::KindTy kind, int32_t value = 0, uint8_t reg = 0) { events->push({offset(), kind, reg, value}); }

  // For VariablePlaces.h, if the function has records that need it.
  void valueEvent(ValueEvent::KindTy kind, int32_t place = 0, OpId v = OpId::None) {
    if (logs_values)
      history.events.push({offset(), kind, v, place});
  }
  // Part `part` of `v` is in the register or word.
  void holds(ValueEvent::KindTy kind, int32_t place, OpId v, unsigned part = 0) {
    if (logs_values)
      valueEvent(kind, place, part || !typeOf(v).isScalar() ? OpId::None : v);
  }
  static int32_t blockLabel(BlockId b) { return 3 * int32_t(b); }
  static int32_t branchLabel(uint32_t i) { return 3 * int32_t(i) + 1; }
  static int32_t padLabel(uint32_t pad) { return 3 * int32_t(pad) + 2; }
  ValueHistory history;
  bool logs_values = false;

  // A branch at `pos` whose distance is not known yet, to a block or an offset.
  struct Branch {
    uint32_t pos, target;
    BlockId block;
    bool is_conditional;
  };
  OwnedVec<Branch> branches;
  // Of the instruction that comes next. Returns its index.
  uint32_t addBranch(BlockId b, bool is_conditional);
  // A condition in the flags: cc, or a combination of cc and cc2. These are the
  // numbers in instructions. The lowest bit inverts one.
  struct Cond {
    enum CombineTy : uint8_t { One, Or, And } combine = One;
    uint8_t cc = 0, cc2 = 0;
    Cond() = default;
    template <class CC>
    Cond(CombineTy combine, CC cc, CC cc2 = {}) : combine(combine), cc(uint8_t(cc)), cc2(uint8_t(cc2)) {}
  };
  static Cond invert(Cond c);
  // Adds a branch, which finish() completes, and returns its index.
  virtual uint32_t jump(BlockId b) = 0;
  virtual uint32_t jumpOn(uint8_t cc, BlockId b) = 0;
  // Jumps to `b`, or forward if it is None. Returns the index of the first
  // branch.
  uint32_t jumpIf(Cond c, BlockId b);
  void bindBranches(uint32_t first, uint32_t last);
  void jumpTo(BlockId b, bool force = false);
  virtual void move(Reg dst, Reg src) = 0;
  // Sets all 64 bits.
  virtual void moveImm(Reg r, uint64_t imm) = 0;
  virtual void moveFPImm(Reg r, uint64_t bits, PartTy ty) = 0;
  // `dst` = `src` extended to 64 bits.
  virtual void extend(Reg dst, Reg src, PartTy ty, bool is_signed) = 0;
  void zext(Reg r, PartTy ty);
  void sext(Reg r, PartTy ty);
  virtual void addImm(Reg dst, Reg src, int64_t imm) = 0;
  // Fills `dst` with the sign bit of `src`.
  virtual void fillSign(Reg dst, Reg src) = 0;
  // `dst` = `base` + `index` * `stride`. `index` may be changed.
  virtual void addScaled(Reg dst, Reg base, Reg index, int64_t stride) = 0;
  // Sets bit 0 of `r` to `c`. Returns whether the other bits are zero.
  virtual bool setCC(Reg r, Cond c) = 0;

  //===--------------------------------------------------------------------===//
  // Function
  //===--------------------------------------------------------------------===//

  void fail(const char *reason) {
    if (failure.empty())
      failure = reason;
  }
  void failType(const char *reason, TypeId t);
  bool failed() const { return !failure.empty(); }

  void computeOrder();
  void analyze();
  void shareSlots();
  bool defersGEP(OpId op);
  // Whether `user` takes the value of `load` as a memory operand.
  virtual bool foldsLoad(OpId user, OpId load) = 0;
  // The result of `op` if it compares the address of a function or variable with null. A program that only tests the
  // address may lack the definition.
  std::optional<bool> nullTest(OpId op) const;
  bool defersCompare(OpId op);
  void hintOperands(OpId op);
  bool isDead(OpId op) const;
  bool hasPhis(BlockId b) const { return (*f)[f->first(b)].opc == Opcode::Phi; }
  bool isPad(BlockId b) const { return (*f)[firstNonPhi(*f, b)].opc == Opcode::LandingPad; }
  virtual void prologue() = 0;
  // Returns, or jumps to the callee. What it returns or passes is in place.
  // Jumps to `callee` if there is one. `is_notrack`: with the prefix notrack.
  virtual void epilogue(Reg callee = NoReg, bool is_notrack = false) = 0;
  // Returns or, if `callee` is a register, jumps to the function in it.
  void leave(Reg callee = NoReg, bool is_notrack = false);
  // Completes the frame and the branches.
  virtual void finish() = 0;
  void assignArguments();
  void compileBlock(BlockId b);
  void compileOp(OpId op);
  void logRecords(uint32_t list);
  void findPlaces();
  void edge(BlockId pred, BlockId succ);
  void reserveForEdges();

  bool allocateObject(OpId op);
  virtual void compileVectorElement(OpId op);
  virtual void compileDynamicAlloca(OpId op) = 0;
  void compileStore(OpId v, const Addr &a, bool is_volatile);
  void compileGEP(OpId op);
  virtual void compileCast(OpId op);
  virtual void compileFPCast(OpId op, PartTy from, PartTy to) = 0;
  std::pair<TypeId, uint64_t> memberAt(TypeId t, std::span<const uint32_t> path);
  void compileExtractValue(OpId op);
  void compileInsertValue(OpId op);
  void compileSelect(OpId op);
  virtual void compileScalarSelect(OpId op) = 0;
  void compileFreeze(OpId op);
  void compileCondBr(OpId op);
  void compileSwitch(OpId op);
  void compileRet(OpId op);
  void compileLandingPad(OpId op);
  void compileResume(OpId op);

  virtual void compileBinary(OpId op) = 0;
  virtual void compileFNeg(OpId op) = 0;
  // Sets the flags to the boolean `v`, or for one that is deferred, compares.
  Cond condition(OpId v) { return isDeferred(v, Value::Compare) ? compare(v) : testBit0(use(v)); }
  virtual Cond testBit0(Reg r) = 0;
  virtual Cond compare(OpId op) = 0;
  // Whether `r` is equal to `imm`, or greater as a signed number.
  virtual Cond compareImm(Reg r, bool is64, int64_t imm, bool greater) = 0;

  void compileCall(OpId op);
  // How an argument on the stack is written.
  static PartTy stackTy(const ABIPart &p) {
    return p.is_packed ? PartTy{p.ty.size, uint8_t(8 * p.ty.size), p.ty.is_fp} : p.ty.is_fp ? f64 : i64;
  }
  uint32_t padFor(BlockId unwind);
  void lowerCall(const Signature &s, std::span<const OpId> args, OpId callee, uint32_t library, OpId op, bool is_vararg,
                 bool may_throw, uint32_t pad, bool is_tail);
  // Calls the address in `callee` or, if it is NoReg, `symbol`.
  virtual void call(Reg callee, uint32_t symbol, bool is_notrack = false) = 0;
  // Allows indirect jumps to lead to this place, if ModuleInfo::tracksBranches().
  virtual void markJumpTarget() {}
  // Copies an argument that is on the stack itself.
  virtual void copyByVal(const Addr &dst, OpId v, uint64_t size) { copyMemory(dst, address(v), size); }
  void callLibrary(std::string_view name, std::span<const OpId> args, OpId op, TypeId result);
  void callMath(const char *name, std::span<const OpId> args, OpId op);
  void compileInvokeEdges(OpId op, uint32_t pad);
  virtual void compileIntrinsic(OpId op, const CallInfo &info, std::span<const OpId> args);
  // Values of the x87 type are only in memory.
  virtual void loadX87Results(OpId) {}
  virtual void storeX87Result(OpId, const ABIPart &) {}

  const SpecialRegs &regs;
  const Func *f = nullptr;
  const FunctionInfo *info = nullptr;
  std::string failure;
  CodeBuffer &buffer;
  OwnedVec<CodeEvent> *events = nullptr;
  FunctionCode *out = nullptr;
  Signature sig;
  OpId sret_arg = OpId::None;

  OwnedVec<BlockId> order;
  // The first of the blocks that run one after the other up to this one: each is the only successor of the one before,
  // and has no other predecessor. Registers stay valid within them.
  OwnedVec<BlockId, BlockId> chain;
  OwnedVec<uint32_t, BlockId> block_offsets;
  // The block laid out after the current one, or None.
  BlockId next_block = BlockId::None;
  bool operands_consumed = false;
  // While moving phi inputs, whose code is on one of several paths.
  bool on_edge = false;
  uint32_t last_loc = 0;
  // Blocks unwound to. A pad with phis has an entry per invoke.
  OwnedVec<BlockId> pads;
  OwnedVec<uint32_t, BlockId> pad_index;

  // The function calls setjmp or the like, after whose second return values are read again.
  bool returns_twice = false;
  // Whether several values may have the same slot.
  bool shares_slots = false;
  // Slots of values of one block after their last use.
  OwnedVec<int32_t> free_slots;
  // The values of the current block that have a slot.
  OwnedVec<OpId> block_spills;
  // Slots for the inputs of phis that edge() copies.
  OwnedVec<int32_t> copy_slots;
  // The edge that edge() saw last, by its place among the predecessors of `succ`.
  struct {
    BlockId succ = BlockId::None;
    uint32_t index = 0;
  } last_edge;

  // Bytes without outgoing arguments.
  uint64_t frame_size = 0;
  // The largest area for stack arguments of a call. It is at the stack pointer, below dynamic allocas.
  uint32_t max_call_frame = 0;
  // The alignment that the stack pointer keeps, and the area for arguments has.
  uint32_t stack_align = 16;
  // Where the code adds the size of that area to the stack pointer, for a dynamic alloca.
  OwnedVec<uint32_t> alloca_sums;
  bool has_dynamic_stack = false, has_calls = false;
};
} // namespace lamvil
