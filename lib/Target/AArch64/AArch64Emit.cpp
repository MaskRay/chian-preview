//===- AArch64Emit.cpp - From allocated MIR to code for AArch64 -----------===//
#include "CodeGen/ABI.h"
#include "Machine/Emit.h"
#include "Target/AArch64/AArch64.h"
#include "Target/AArch64/AArch64InlineAsm.h"

namespace lamvil::mir {
using namespace a64;

namespace {
// What the immediate of an instruction is, and where its registers go. By
// default the sources are rn, rm and ra.
enum class Fields : uint8_t {
  None,
  Shift,
  // The only source is rm.
  ShiftOne,
  Extend,
  Arithmetic,
  Logical,
  // immr << 6 | imms
  Bitfield,
  Condition,
  InvertedCondition,
  ConditionalCompare,
  Copy,
  CopyVector,
  // The immediate is a part of the word.
  InPlace,
  // The same, but the first source is the result, and the others are rn and rm.
  Tied,
  // The last source is rm, and the immediate is a part of the word.
  TableIndex,
  Load,
  LoadSigned,
  LoadSigned32,
  Store,
  StoreZero,
  Atomic,
  AtomicUpdate,
  CompareAndSwap,
  Prefetch,
  Special
};
struct Instruction {
  uint32_t word;
  Fields fields;
};
} // namespace

constexpr Instruction instructions[] = {
#define A64OP(Name, Form, Word, F) {Word, Fields::F},
#include "Target/AArch64/AArch64Operations.def"
};
constexpr MOpcode first_opcode = MOpcode::ADDWrs;

static const Instruction &instructionOf(MOpcode opc) {
  assert(opc >= first_opcode);
  return instructions[unsigned(opc) - unsigned(first_opcode)];
}

namespace {
class AArch64Emitter final : public Emitter {
public:
  AArch64Emitter(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info, FunctionCode &out,
                 const RegisterMoves &moves);

private:
  uint32_t chooseSaved(const RegUnits &used) override;
  void emitPrologue() override;
  void emitEpilogue(bool returns) override;
  void setCFA(bool in_frame) override;
  void moveStackPointer(int64_t size) override { e.instImm(ADD, true, a64::SP, a64::SP, size); }
  void emit(const Operation &op) override;
  void emitNext(const Operation &op, const Operation &next) override {
    if (!foldTest(op, next) && !pairAccesses(op, next))
      emit(op);
  }
  void emitReturn() override { e.word(RET); }
  void emitExit(const Operation &op) override;
  void emitConditional(Operation &op, Block &taken, Block &other, Block *next) override;
  uint32_t branchSize(const Branch &b) const override { return b.is_long && b.condition != always ? 8 : 4; }
  bool reaches(const Branch &b, int32_t distance) const override;
  void writeBranch(const Branch &b, int32_t distance) override;

  // The registers and the immediate or condition of an instruction.
  struct Operands {
    Reg to = 0, from[3] = {};
    unsigned num_sources = 0, condition = 0;
    int64_t imm = 0;
  };
  Operands operandsOf(const Operation &op) const;
  // An undefined value has no register, and any will do.
  static Reg regOf(const Value &v) {
    return v.type.reg                                         ? encodingOfA64(v.type.reg)
           : isSubClass(v.type.reg_class, uint8_t(A64::GR64)) ? Reg(a64::X0)
                                                              : Reg(a64::V0);
  }
  static const AddressMode &addressOf(const Operation &op) {
    return op.props[op.name->findSpec(OperandSpec::Address)->field].address;
  }
  Mem memOf(const Operation &op);
  void emitAccess(const Operation &op, Access kind, unsigned size, Reg r);
  void emitAddress(const Operation &op, Reg to);
  void emitConstant(MOpcode opc, Reg to, uint64_t v);
  void emitCall(const Operation &op, const Operands &x);
  bool foldTest(const Operation &op, const Operation &next);
  std::optional<uint64_t> fieldOf(const Operation &op) const;
  bool isUpdated(const Operation &op) const {
    const std::optional<uint64_t> field = fieldOf(op);
    return field && accesses.lookup(*field) == 3;
  }
  void prepareBlock(Block &b) override;
  bool canPair(const Operation &op, const Operation &next);
  bool canSwap(const Operation &op, const Operation &other);
  template <class It> void gatherPairs(It i, It end);
  // What a load writes or a store reads.
  Reg accessedReg(const Operation &op) const {
    const Operands x = operandsOf(op);
    const Fields fields = instructionOf(op.name->opcode).fields;
    return fields == Fields::Store ? x.from[0] : fields == Fields::StoreZero ? Reg(XZR) : x.to;
  }
  bool pairAccesses(const Operation &op, const Operation &next);

  // Calls `visit(first, second, offset, is_fp)` for the saved pairs, the lowest
  // one first, with the offset from the lowest one.
  template <class F> void forEachPair(F visit) const {
    for (unsigned i = saved.size(), offset = 0; i; i -= 2, offset += 16)
      visit(saved[i - 1], saved[i - 2], offset, isFP(saved[i - 1]));
    visit(a64::X29, a64::X30, 8 * saved.size(), false);
  }
  uint32_t localSize() const { return has_red_zone ? 0 : frame_size + outgoing_size; }
  // The bytes of the saved registers and of what is below them, if the function
  // adjusts the stack pointer only once.
  uint32_t sizeAtOnce() const {
    const uint32_t size = localSize() + pushed;
    return size > 512 || has_frame_pointer ? 0 : size;
  }
  void saveOffsets();

  AArch64Encoder e;
  // By fieldOf(): 1 if the function loads it, 2 if it stores it, or both.
  DenseMap<uint64_t, uint8_t> accesses;
  // Pairs, of which the first register is above the second.
  SmallVector<Reg, 18> saved;
  // The bytes of the saved registers with x29 and x30; 0 for a function that
  // does not save those.
  uint32_t pushed = 0;
  bool are_saves_known = false, cfa_in_frame = false;
  // Of the branch that ends the block: cbz, cbnz, tbz or tbnz.
  uint32_t test = 0;
};
} // namespace

//===----------------------------------------------------------------------===//
// Frame
//===----------------------------------------------------------------------===//

// Pairs in the order that Mach-O's compact unwind information has:
//   x30, x29, x19, x20, ..., d8, d9, ..., objects, arguments of calls
uint32_t AArch64Emitter::chooseSaved(const RegUnits &used) {
  for (unsigned i = 0; i != std::size(A64::callee_saved); i += 2)
    if (used.test(A64::callee_saved[i]) || used.test(A64::callee_saved[i + 1]))
      saved.push_back(encodingOfA64(A64::callee_saved[i])), saved.push_back(encodingOfA64(A64::callee_saved[i + 1]));
  saves_registers = !saved.empty();
  if (saves_registers || has_calls || has_frame_pointer)
    pushed = 16 + 8 * saved.size();
  return pushed;
}

void AArch64Emitter::saveOffsets() {
  if (are_saves_known || !pushed)
    return;
  are_saves_known = true;
  forEachPair([&](Reg a, Reg b, uint32_t offset, bool) {
    auto number = [](Reg r) { return uint8_t(isFP(r) ? 64 + (r - a64::V0) : r); };
    event(CodeEvent::Offset, int32_t(offset) - int32_t(pushed), number(a));
    event(CodeEvent::Offset, int32_t(offset + 8) - int32_t(pushed), number(b));
  });
}

void AArch64Emitter::emitPrologue() {
  const uint32_t locals = localSize();
  cfa_in_frame = true;
  if (!pushed) {
    if (locals)
      moveStackPointer(-int64_t(locals)), event(CodeEvent::DefCfaOffset, locals);
    return;
  }
  const uint32_t below = locals && sizeAtOnce() ? locals : 0;
  if (below) {
    moveStackPointer(-int64_t(below + pushed));
    event(CodeEvent::DefCfaOffset, below + pushed);
  }
  forEachPair([&](Reg a, Reg b, uint32_t offset, bool is_fp) {
    const uint32_t store = is_fp ? 0x6d000000 : 0xa9000000;
    const bool is_push = !below && !offset;
    e.pair(is_push ? store | 1 << 23 : store, a & 31, b & 31, a64::SP, is_push ? -int64_t(pushed) : below + offset);
    if (is_push)
      event(CodeEvent::DefCfaOffset, pushed);
  });
  e.instImm(ADD, true, a64::X29, a64::SP, below + pushed - 16);
  event(CodeEvent::DefCfa, 16, a64::X29);
  saveOffsets();
  if (below)
    return;
  if (has_frame_pointer && frame_align > 16) {
    e.instImm(SUB, true, a64::X16, a64::SP, locals);
    e.instImm(AND, true, a64::SP, a64::X16, -int64_t(frame_align));
  } else if (locals) {
    moveStackPointer(-int64_t(locals));
  }
}

void AArch64Emitter::emitEpilogue(bool) {
  const uint32_t locals = localSize();
  cfa_in_frame = false;
  if (!pushed) {
    if (locals)
      moveStackPointer(locals), event(CodeEvent::DefCfaOffset, 0);
    return;
  }
  const uint32_t below = locals && sizeAtOnce() ? locals : 0;
  if (has_frame_pointer)
    e.instImm(SUB, true, a64::SP, a64::X29, pushed - 16);
  else if (locals && !below)
    moveStackPointer(locals);
  event(CodeEvent::DefCfa, below + pushed, a64::SP);
  // The highest pair first; the last one also moves the stack pointer.
  struct Pair {
    Reg a, b;
    uint32_t offset;
    bool is_fp;
  };
  SmallVector<Pair, 10> pairs;
  forEachPair([&](Reg a, Reg b, uint32_t offset, bool is_fp) { pairs.push_back({a, b, offset, is_fp}); });
  for (unsigned i = pairs.size(); i--;) {
    const auto [a, b, offset, is_fp] = pairs[i];
    if (!i && !below)
      e.pair(is_fp ? 0x6cc00000 : 0xa8c00000, a & 31, b & 31, a64::SP, pushed);
    else
      e.pair(is_fp ? 0x6d400000 : 0xa9400000, a & 31, b & 31, a64::SP, below + offset);
  }
  if (below)
    moveStackPointer(below + pushed);
  event(CodeEvent::DefCfaOffset, 0);
}

void AArch64Emitter::setCFA(bool in_frame) {
  if (in_frame)
    saveOffsets();
  if (in_frame == cfa_in_frame)
    return;
  cfa_in_frame = in_frame;
  if (in_frame && pushed)
    event(CodeEvent::DefCfa, 16, a64::X29);
  else
    event(CodeEvent::DefCfa, in_frame ? localSize() : 0, a64::SP);
}

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

Mem AArch64Emitter::memOf(const Operation &op) {
  const AddressMode &mode = addressOf(op);
  const ConstantAddress &a = mode.address;
  Mem m{.disp = a.offset};
  if (mode.base >= 0)
    m.base = regOf(*op.operands[mode.base]->get());
  if (mode.index >= 0) {
    m.index = regOf(*op.operands[mode.index]->get());
    m.scale = 1 << mode.scale, m.extension = mode.extension;
  }
  if (a.symbol_kind == ConstantAddress::NoSymbol)
    return m;
  if (a.symbol_kind == ConstantAddress::JumpTable) {
    m.symbol = tableSymbol(*a.table_block);
    m.reloc = Reloc::PageOff12;
    return m;
  }
  if (a.symbol_kind == ConstantAddress::Constant) {
    m.symbol = first_constant_symbol + a.symbol;
    m.reloc = Reloc::PageOff12;
    return m;
  }
  if (a.symbol_kind == ConstantAddress::Global) {
    m.symbol = a.symbol;
    m.reloc =
        a.relocation == Reloc::GotPageOff12 || a.relocation == Reloc::TlvPageOff12 ? a.relocation : Reloc::PageOff12;
    return m;
  }
  assert(a.symbol_kind == ConstantAddress::Slot && m.base == NoReg);
  const StackObject &x = *a.object;
  m.base = a64::SP;
  if (x.has_incoming_offset) {
    m.disp += x.incoming_offset;
    if (in_frame && pushed)
      m.base = a64::X29, m.disp += 16;
    else if (in_frame)
      m.disp += localSize();
  } else if (!x.has_outgoing_offset) {
    m.disp += object_offsets[x.id];
    if (in.has_dynamic_stack)
      m.base = a64::X29, m.disp -= frame_size + pushed - 16;
    else
      m.disp += has_red_zone ? -int64_t(frame_size) : outgoing_size;
  }
  return m;
}

void AArch64Emitter::emitAccess(const Operation &op, Access kind, unsigned size, Reg r) {
  Mem m = memOf(op);
  if (m.reloc != Reloc::None) {
    m.base = kind != Access::Store && !isFP(r) ? r : Reg(a64::X16);
    e.symbolPage(m.base, m.symbol, m.disp,
                 m.reloc == Reloc::PageOff12      ? Reloc::Page21
                 : m.reloc == Reloc::GotPageOff12 ? Reloc::GotPage21
                                                  : Reloc::TlvPage21);
  } else if (!AArch64Encoder::isValid(m, size)) {
    e.instImm(ADD, true, a64::X16, m.base, m.disp);
    m = {.base = a64::X16, .index = m.index, .scale = m.scale, .extension = m.extension};
  }
  e.access(kind, r, size, m);
}

void AArch64Emitter::emitAddress(const Operation &op, Reg to) {
  const Mem m = memOf(op);
  if (m.reloc != Reloc::None)
    return e.symbolAddress(to, m.symbol, m.disp);
  e.instImm(ADD, true, to, m.base, m.disp);
}

static bool isStore(Fields x) { return x == Fields::Store || x == Fields::StoreZero; }

static std::optional<Fields> getAccess(const Operation &op) {
  if (op.name->opcode < first_opcode)
    return std::nullopt;
  const Fields fields = instructionOf(op.name->opcode).fields;
  return fields == Fields::Load || fields == Fields::LoadSigned || fields == Fields::LoadSigned32 || isStore(fields)
             ? std::optional(fields)
             : std::nullopt;
}

// What a general register is loaded from or stored to, if a later iteration or call can use it again: the base
// register, the offset and the size. Not if the base changes in the loop.
std::optional<uint64_t> AArch64Emitter::fieldOf(const Operation &op) const {
  if (!getAccess(op))
    return std::nullopt;
  const AddressMode &mode = addressOf(op);
  if (mode.base < 0 || mode.index >= 0 || isFP(accessedReg(op)))
    return std::nullopt;
  const Value &base = *op.operands[mode.base]->get();
  if (const Loop *loop = cfg.loops.getLoopFor(*op.parent);
      loop->depth && loop == cfg.loops.getLoopFor(*base.getBlock()))
    return std::nullopt;
  return uint64_t(regOf(base)) << 40 | uint64_t(instructionOf(op.name->opcode).word) << 32 |
         uint32_t(mode.address.offset);
}

// Whether LDP, LDPSW or STP can do both, `op` first.
bool AArch64Emitter::canPair(const Operation &op, const Operation &next) {
  const std::optional<Fields> fields = getAccess(op), next_fields = getAccess(next);
  if (!fields || !next_fields || (isStore(*fields) ? !isStore(*next_fields) : fields != next_fields))
    return false;
  const int64_t size = instructionOf(op.name->opcode).word;
  if (size < 4 || size != instructionOf(next.name->opcode).word || addressOf(op).is_volatile ||
      addressOf(next).is_volatile)
    return false;
  const Mem x = memOf(op), y = memOf(next);
  const int64_t disp = std::min(x.disp, y.disp);
  if (x.reloc != Reloc::None || y.reloc != Reloc::None || x.index != NoReg || y.index != NoReg || x.base != y.base ||
      std::abs(y.disp - x.disp) != size || disp % size || disp < -64 * size || disp >= 64 * size)
    return false;
  const Reg a = accessedReg(op), b = accessedReg(next);
  // Apple's cores load what they have stored to the same register and offset without latency, but not with pairs.
  return isFP(a) == isFP(b) && (isStore(*fields) || (a != b && a != x.base)) && !isUpdated(op) && !isUpdated(next);
}

// Whether the access `op` can trade places with `other`, which is next to it.
bool AArch64Emitter::canSwap(const Operation &op, const Operation &other) {
  auto reads = [](const Operation &op) {
    RegUnits units;
    for (const Operand *o : op.operands)
      if (const Value *v = o->get(); v && v->type.isRegister())
        units |= getUnits(v->type.reg);
    return units;
  };
  auto writes = [](const Operation &op) {
    RegUnits units = getClobberMask(op);
    for (const Value *v : op.results)
      if (v->type.isRegister())
        units |= getUnits(v->type.reg);
    return units;
  };
  const RegUnits written = writes(op), changed = writes(other);
  if (written.intersects(changed) || written.intersects(reads(other)) || reads(op).intersects(changed))
    return false;
  const std::optional<Fields> fields = getAccess(other);
  if (!fields) {
    auto is_effect = [](const Value *v) { return v && v->type.isState() && !isFrameReady(v); };
    return none_of(other.results, is_effect) &&
           none_of(other.operands, [&](const Operand *o) { return is_effect(o->get()); });
  }
  const AddressMode &mode = addressOf(op), &other_mode = addressOf(other);
  auto is_spill = [](const AddressMode &x) { return x.address.object && x.address.object->is_spill_slot; };
  if (other_mode.is_volatile)
    return false;
  if ((!isStore(*getAccess(op)) && !isStore(*fields)) || is_spill(mode) != is_spill(other_mode))
    return true;
  const Mem x = memOf(op), y = memOf(other);
  const int64_t distance = y.disp - x.disp;
  return x.base == y.base && y.reloc == Reloc::None && y.index == NoReg &&
         (distance >= int64_t(instructionOf(op.name->opcode).word) ||
          -distance >= int64_t(instructionOf(other.name->opcode).word));
}

// Moves accesses in [i, end) next to earlier ones that they can be a pair with.
template <class It> void AArch64Emitter::gatherPairs(It i, It end) {
  constexpr ptrdiff_t window = 16;
  for (; i != end; ++i) {
    if (!getAccess(**i))
      continue;
    const It last = i + std::min(window, end - i);
    for (It j = i + 1; j != last && !(*j)->name->hasTrait(Trait::Call); ++j)
      if (canPair(**i, **j) && std::all_of(i + 1, j, [&](const Operation *x) { return canSwap(**j, *x); })) {
        std::rotate(i + 1, j, j + 1);
        ++i;
        break;
      }
  }
}

// Register allocation has added accesses.
void AArch64Emitter::prepareBlock(Block &b) {
  const std::span<Operation *> ops(b.operations.begin(), b.operations.size() - 1);
  gatherPairs(ops.begin(), ops.end());
  gatherPairs(ops.rbegin(), ops.rend());
}

// Two loads or stores of neighbours become one instruction.
bool AArch64Emitter::pairAccesses(const Operation &op, const Operation &next) {
  if ((in.has_dynamic_stack && !outgoing) || !canPair(op, next))
    return false;
  const auto [size, fields] = instructionOf(op.name->opcode);
  const Mem x = memOf(op), y = memOf(next);
  Reg a = accessedReg(op), b = accessedReg(next);
  if (y.disp < x.disp)
    std::swap(a, b);
  setLoc(op);
  const uint32_t word = isFP(a)                        ? 0x2d000000 | (std::countr_zero(size) - 2) << 30
                        : size == 8                    ? 0xa9000000
                        : fields == Fields::LoadSigned ? 0x69000000
                                                       : 0x29000000;
  const uint32_t disp = std::min(x.disp, y.disp) / int64_t(size);
  e.word(word | uint32_t(!isStore(fields)) << 22 | (disp & 0x7f) << 15 | (b & 31) << 10 | x.base << 5 | (a & 31));
  ++next_op;
  return true;
}

//===----------------------------------------------------------------------===//
// Instructions
//===----------------------------------------------------------------------===//

AArch64Emitter::Operands AArch64Emitter::operandsOf(const Operation &op) const {
  Operands x;
  for (const OperandSpec &spec : op.name->specs) {
    if (spec.kind == OperandSpec::WriteRegister && !spec.is_fixed_reg)
      x.to = regOf(*op.results[spec.index]);
    else if (spec.kind == OperandSpec::ReadRegister && !spec.is_fixed_reg)
      x.from[x.num_sources++] = regOf(*op.operands[spec.index]->get());
    else if (spec.kind == OperandSpec::Immediate)
      x.imm = op.props[spec.field].integer;
    else if (spec.kind == OperandSpec::ConditionCode)
      x.condition = op.props[spec.field].condition_code;
  }
  return x;
}

void AArch64Emitter::emitConstant(MOpcode opc, Reg to, uint64_t v) {
  const uint32_t rd = to & 31;
  switch (opc) {
  case MOpcode::MOViXmm:
    return e.moveImm(to, v);
  case MOpcode::MOViWmm:
    v = uint32_t(v);
    if (v >> 16 == 0xffff)
      return e.word(0x12800000 | uint32_t(~v & 0xffff) << 5 | rd);
    if (v >> 16 && v & 0xffff)
      if (std::optional<uint32_t> bits = encodeLogicalImm(v, false))
        return e.word(0x32000000 | *bits | XZR << 5 | rd);
    return e.moveImm(to, v);
  default:
    break;
  }
  const bool is_double = opc == MOpcode::FMOViDmm;
  if (!v)
    return e.word(0x2f00e400 | rd);
  if (std::optional<uint32_t> imm =
          encodeFPImm(is_double ? v : std::bit_cast<uint64_t>(double(std::bit_cast<float>(uint32_t(v))))))
    return e.word(0x1e201000 | uint32_t(is_double) << 22 | *imm << 13 | rd);
  e.moveImm(a64::X17, is_double ? v : uint32_t(v));
  e.convert(FMOVtoFP, is_double, is_double, to, a64::X17);
}

void AArch64Emitter::emitCall(const Operation &op, const Operands &x) {
  // TODO: calls that do not throw need no entry.
  const bool is_invoke = op.name->shape == ControlFlow::Invoke;
  if (is_invoke)
    event(CodeEvent::Invoke, padFor(*op.parent->outs[1]->dest));
  else
    event(CodeEvent::Throw);
  if (const OperandSpec *spec = op.name->findSpec(OperandSpec::CallTarget))
    e.branch(true, op.props[spec->field].address.address.symbol);
  else
    e.word(instructionOf(op.name->opcode).word | x.from[0] << 5);
  values.call(op, buffer.offset());
  if (is_invoke)
    event(CodeEvent::InvokeEnd);
  else if (outgoing)
    moveStackPointer(outgoing);
  outgoing = 0;
}

void AArch64Emitter::emit(const Operation &op) {
  if (op.name->opcode == MOpcode::NONE || op.hasTrait(Trait::NoCode))
    return;
  setLoc(op);
  makeOutgoing(op);
  const Operands x = operandsOf(op);
  if (op.name->opcode == MOpcode::INLINE_ASM64) {
    if (std::string error = encodeInlineAsm(*in.module, e, in.module->assembly[x.imm], memOf(op)); !error.empty())
      failure = "inline asm: " + error;
    return;
  }
  if (op.hasTrait(Trait::Call))
    return emitCall(op, x);
  const auto [word, fields] = instructionOf(op.name->opcode);
  const bool is64 = word >> 31;
  const uint32_t rd = x.to & 31, rn = x.from[0] & 31, rm = x.from[1] & 31, ra = x.from[2] & 31, imm = x.imm;
  const uint32_t regs = rm << 16 | rn << 5 | rd;
  switch (fields) {
  case Fields::None:
    return e.word(word | regs | ra << 10);
  case Fields::Shift:
    return e.word(word | regs | (imm >> 6) << 22 | (imm & 63) << 10);
  case Fields::ShiftOne:
    return e.word(word | rn << 16 | rd | (imm >> 6) << 22 | (imm & 63) << 10);
  case Fields::Extend:
    return e.word(word | regs | imm << 10);
  case Fields::Arithmetic:
  case Fields::Logical:
    // Those that only set the flags have the zero register in `word`.
    return e.instImm(Inst((word & 0x60000000) | (fields == Fields::Logical ? AND : ADD)), is64, rd | (word & 31), rn,
                     x.imm);
  case Fields::Bitfield:
    return e.word(word | regs | imm << 10);
  case Fields::Condition:
    return e.word(word | regs | x.condition << 12);
  case Fields::InvertedCondition:
    return e.word(word | rd | (x.condition ^ 1) << 12);
  case Fields::ConditionalCompare:
    return e.word(word | rn << 5 | (x.num_sources == 1 ? imm >> 4 : rm) << 16 | x.condition << 12 | (imm & 15));
  case Fields::Copy:
    if (x.to == a64::SP || x.from[0] == a64::SP)
      return e.instImm(ADD, true, x.to, x.from[0], 0);
    if (x.to == x.from[0] && (is64 || clearsUpperHalf(*op.operands[0]->get())))
      return;
    return e.word(word | rn << 16 | rd);
  case Fields::CopyVector:
    return x.to == x.from[0] ? void() : e.word(word | rn << 16 | rn << 5 | rd);
  case Fields::InPlace:
    return e.word(word | regs | imm);
  case Fields::Tied:
    return e.word(word | ra << 16 | rm << 5 | rd | imm);
  case Fields::TableIndex:
    return e.word(word | (x.num_sources == 2 ? rm : rn) << 16 | rd | imm);
  case Fields::Load:
    return emitAccess(op, Access::Load, word, x.to);
  case Fields::LoadSigned:
    return emitAccess(op, Access::LoadSigned, word, x.to);
  case Fields::LoadSigned32:
    return emitAccess(op, Access::LoadSigned32, word, x.to);
  case Fields::Store:
    return emitAccess(op, Access::Store, word, x.from[0]);
  case Fields::StoreZero:
    return emitAccess(op, Access::Store, word, XZR);
  case Fields::Atomic:
    // A store has its value as the first source.
    return e.word(word | imm << 30 | (x.num_sources == 2 ? rm << 5 | rn : rn << 5 | rd));
  case Fields::AtomicUpdate:
    return e.word(word | imm << 30 | rn << 16 | rm << 5 | rd);
  case Fields::CompareAndSwap:
    // The expected number is in the register of the result.
    return e.word(word | imm << 30 | rd << 16 | ra << 5 | rm);
  case Fields::Prefetch:
    return e.word(word | rn << 5 | imm);
  case Fields::Special:
    if (op.name->opcode == MOpcode::MOVXaddr)
      return emitAddress(op, x.to);
    return emitConstant(op.name->opcode, x.to, x.imm);
  }
}

//===----------------------------------------------------------------------===//
// Branches
//===----------------------------------------------------------------------===//

// Whether `op` compares with 0 or tests a bit for the jump `next` alone.
static bool isTest(const Operation &op, const Operation &next) {
  const unsigned condition = *getTestedCondition(const_cast<Operation &>(next));
  const OperandSpec *spec = op.name->findSpec(OperandSpec::Immediate);
  if (!spec || condition > 15 || op.results.back()->getNumUses() != 1)
    return false;
  const uint64_t imm = op.props[spec->field].integer;
  const bool is_equality = condition <= unsigned(CC::NE);
  switch (op.name->opcode) {
  case MOpcode::CMPWri:
  case MOpcode::CMPXri:
    return !imm && (is_equality || condition == unsigned(CC::LT) || condition == unsigned(CC::GE));
  case MOpcode::TSTWri:
  case MOpcode::TSTXri:
    return std::has_single_bit(imm) && is_equality;
  default:
    return false;
  }
}

// Whether the jump `next`, the only reader of the flags of `op`, can do the test.
bool AArch64Emitter::foldTest(const Operation &op, const Operation &next) {
  if (next.name->opcode != MOpcode::Bcc || next.operands[0]->get()->getDefiningOperation() != &op || !isTest(op, next))
    return false;
  // Without a choice there is no conditional jump to do it.
  const Block &b = *next.parent;
  if (forwards[b.outs[0]->dest->number] == forwards[b.outs[1]->dest->number])
    return true;
  const Operands x = operandsOf(op);
  const uint32_t is64 = instructionOf(op.name->opcode).word >> 31, rt = x.from[0];
  const CC cc = CC(*getTestedCondition(const_cast<Operation &>(next)));
  auto test_bit = [&](unsigned bit, bool is_set) {
    test = 0x36000000 | uint32_t(is_set) << 24 | (bit >> 5) << 31 | (bit & 31) << 19 | rt;
  };
  if (op.name->opcode == MOpcode::TSTWri || op.name->opcode == MOpcode::TSTXri)
    test_bit(std::countr_zero(uint64_t(x.imm)), cc == CC::NE);
  else if (cc == CC::EQ || cc == CC::NE)
    test = 0x34000000 | is64 << 31 | uint32_t(cc == CC::NE) << 24 | rt;
  else
    test_bit(is64 ? 63 : 31, cc == CC::LT);
  setLoc(op);
  return true;
}

void AArch64Emitter::emitConditional(Operation &op, Block &taken, Block &other, Block *next) {
  const unsigned condition = *getTestedCondition(op);
  const uint32_t word = std::exchange(test, 0);
  auto branch_if = [&](unsigned cc, bool inverts, Block &to) {
    branch((cc & 15) ^ inverts, to);
    if (word)
      branches.back().word = word ^ uint32_t(inverts) << 24;
  };
  // One of two conditions.
  const unsigned second = condition >> 4;
  if (second)
    branch_if(condition, false, taken);
  const unsigned last = second ? second - 1 : condition;
  if (&taken == next)
    return branch_if(last, true, other);
  branch_if(last, false, taken);
  jump(other, next);
}

void AArch64Emitter::emitExit(const Operation &op) {
  if (op.name->opcode == MOpcode::RET)
    return e.word(RET);
  if (const OperandSpec *spec = op.name->findSpec(OperandSpec::CallTarget))
    e.branch(false, op.props[spec->field].address.address.symbol);
  else
    e.word(instructionOf(op.name->opcode).word | operandsOf(op).from[0] << 5);
}

// Whether tbz or tbnz tests, which have 14 bits for the distance.
static bool testsBit(uint32_t word) { return (word & 0x7e000000) == 0x36000000; }

bool AArch64Emitter::reaches(const Branch &b, int32_t distance) const {
  if (b.condition == always)
    return true;
  const int32_t limit = testsBit(b.word) ? 1 << 15 : 1 << 20;
  return distance >= 4 - limit && distance < limit - 4;
}

// The distance is from the end, but the instruction has it from its beginning.
void AArch64Emitter::writeBranch(const Branch &b, int32_t distance) {
  auto append = [&](uint32_t w) { out.bytes.append(std::span(reinterpret_cast<const uint8_t *>(&w), 4)); };
  const uint32_t words = uint32_t(distance / 4 + 1);
  if (b.condition != always) {
    // Over the unconditional one, if that has to go the distance.
    const uint32_t word = b.word ? b.word ^ uint32_t(b.is_long) << 24 : Bcond | (b.condition ^ uint32_t(b.is_long));
    append(word | ((b.is_long ? 2 : words) & (testsBit(b.word) ? 0x3fff : 0x7ffff)) << 5);
    if (!b.is_long)
      return;
  }
  append(B | (words & 0x3ffffff));
}

static RegUnits calleeSaved() {
  RegUnits units;
  for (PhysReg r : A64::callee_saved)
    units |= getUnits(r);
  return units;
}

AArch64Emitter::AArch64Emitter(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info,
                               FunctionCode &out, const RegisterMoves &moves)
    : Emitter(in, f, cfg, info, out, e,
              {.callee_saved = calleeSaved(),
               .flags = A64::NZCV,
               .frame_align = 16,
               .aligns_loops = false,
               .moves = moves,
               .number = [](PhysReg r) { return r < A64::NZCV ? encodingOfA64(r) : NoReg; },
               .get_constant =
                   [](const Operation &op, uint64_t &constant) {
                     const MOpcode opc = op.name->opcode;
                     if (opc != MOpcode::FMOViSmm && opc != MOpcode::FMOViDmm)
                       return getA64RegisterConstant(op, constant);
                     constant = op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer;
                     return true;
                   },
               .address = MOpcode::MOVXaddr,
               .get_base = [](const Operation &op, int64_t &addend) -> const Operand * {
                 if (op.name->opcode != MOpcode::ADDWri && op.name->opcode != MOpcode::ADDXri)
                   return nullptr;
                 addend = op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer;
                 return op.operands[0];
               }}) {
  for (const Block *b : f.blocks)
    for (const Operation *op : b->operations)
      if (const std::optional<uint64_t> field = fieldOf(*op))
        accesses[*field] |= isStore(*getAccess(*op)) ? 2 : 1;
}

std::string AArch64Generator::emit(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info,
                                   FunctionCode &out) const {
  return AArch64Emitter(in, f, cfg, info, out, traits.moves).run();
}
} // namespace lamvil::mir
