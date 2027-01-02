//===- X86Emit.cpp - From allocated MIR to bytes for x86-64 ---------------===//
#include "CodeGen/ABI.h"
#include "Machine/Emit.h"
#include "Target/X86/X86.h"
#include "Target/X86/X86ABI.h"
#include "Target/X86/X86InlineAsm.h"

namespace lamvil::mir {
namespace {
class X86Emitter final : public Emitter {
public:
  X86Emitter(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info, FunctionCode &out,
             const RegisterMoves &moves);

private:
  uint32_t chooseSaved(const RegUnits &used) override;
  void emitPrologue() override;
  void emitEpilogue(bool returns) override;
  void setCFA(bool in_frame) override;
  bool isCall(const Operation &op) const override;
  void markJumpTarget() override {
    if (in.module->tracksBranches())
      e.inst(x86::ENDBR64);
  }
  void emitEntry() override {
    if (info.calls_fentry)
      e.branch(/*is_call=*/true, in.module->fentry);
  }
  void moveStackPointer(int64_t size) override;
  uint32_t dropPages(uint32_t size, uint32_t cfa);
  void emit(const Operation &op) override;
  void branchToCallee(const Operation &op, bool is_call);
  void branchToRegister(const Operation &op, bool is_call);
  void emitNext(const Operation &op, const Operation &next) override {
    if (!foldCopy(op, next) && !foldVectorCopy(op, next) && !foldAsmGoto(op, next))
      emit(op);
  }
  void emitReturn(const Operation &op) override;
  void emitExit(const Operation &op) override;
  void emitConditional(Operation &op, Block &taken, Block &other, Block *next) override;
  uint32_t branchSize(const Branch &b) const override { return !b.is_long ? 2 : b.condition == always ? 5 : 6; }
  bool reaches(const Branch &, int32_t distance) const override { return distance == int8_t(distance); }
  void writeBranch(const Branch &b, int32_t distance) override;
  void appendNops(uint32_t size) override;

  Mem memOf(const Operation &op, const AddressMode &mode);
  void encode(const Operation &op, const Encoding &enc);
  bool areFlagsLive();
  bool foldCopy(const Operation &copy, const Operation &op);
  bool foldVectorCopy(const Operation &copy, const Operation &op);
  bool foldAsmGoto(const Operation &op, const Operation &compare);
  void shortenLastJump(uint32_t num_labels);
  bool shrinkLea(const Operation &op);
  void emitCall(const Operation &op);
  void emitAssembly(const Operation &op, bool leaves_labels);
  void saveVarargs(const Operation &op);
  // An undefined value has no register, and any will do.
  static lamvil::Reg regOf(const Value &v) {
    return v.type.reg ? encodingOf(v.type.reg) : v.type.reg_class == X86::VR128 ? lamvil::XMM0 : lamvil::RAX;
  }

  X86Encoder e;
  const bool has_avx = (info.x86_features & x86_avx) == x86_avx;
  // The register that foldVectorCopy() reads instead of the copy, or NoReg.
  lamvil::Reg copied_from = NoReg;
  // In the order of the pushes, without rbp if it is the frame pointer.
  SmallVector<lamvil::Reg, 6> saved;
  bool are_saves_known = false, cfa_in_frame = false;
  // Where areFlagsLive() stopped in the block `flags_block`, and what it found.
  const Block *flags_block = nullptr;
  size_t next_flags = 0;
  bool are_next_flags_read = false;
  // The block behind an asm goto that the conditional jump at the end of the current block became part of, or null.
  Block *behind_asm = nullptr;
};
} // namespace

// The order of the pushes.
constexpr lamvil::Reg callee_saved[] = {lamvil::RBP, lamvil::R15, lamvil::R14, lamvil::R13, lamvil::R12, lamvil::RBX};

// Subtracts the whole pages of `size` from rsp and touches them. Returns the rest. `cfa`: the offset of the canonical
// frame address from rsp.
uint32_t X86Emitter::dropPages(uint32_t size, uint32_t cfa) {
  const uint32_t rest = size % X86Encoder::stack_page, end = cfa + size - rest;
  if (size < 5 * X86Encoder::stack_page) {
    while (cfa != end) {
      e.aluImm(AluOp::SUB, 8, lamvil::RSP, X86Encoder::stack_page);
      cfa += X86Encoder::stack_page;
      if (!has_frame_pointer)
        event(CodeEvent::DefCfaOffset, cfa);
      e.touchStack();
    }
    return rest;
  }
  // No argument is in r10.
  e.inst(x86::LEA, 8, lamvil::R10, Mem{.base = lamvil::RSP, .disp = int64_t(rest) - size});
  if (!has_frame_pointer)
    event(CodeEvent::DefCfa, end, dwarfNumber(lamvil::R10, /*is_aarch64=*/false));
  e.dropPagesTo(lamvil::R10);
  if (!has_frame_pointer)
    event(CodeEvent::DefCfa, end, dwarf_rsp);
  return rest;
}

void X86Emitter::moveStackPointer(int64_t size) {
  if (in.module->probes_stack && -size >= X86Encoder::stack_page)
    failure = "large arguments on the stack with probes";
  e.inst(x86::LEA, 8, lamvil::RSP, Mem{.base = lamvil::RSP, .disp = size});
}

void X86Emitter::emitPrologue() {
  auto offset = [&](unsigned n) { return -16 - 8 * int(n); };
  uint32_t cfa = 8;
  if (has_frame_pointer) {
    e.push(lamvil::RBP);
    event(CodeEvent::DefCfaOffset, 16);
    event(CodeEvent::Offset, offset(0), dwarf_rbp);
    e.inst(x86::MOVmr, 8, lamvil::RSP, lamvil::RBP);
    event(CodeEvent::DefCfaRegister, 0, dwarf_rbp);
  }
  for (lamvil::Reg r : saved) {
    e.push(r);
    if (!has_frame_pointer)
      event(CodeEvent::DefCfaOffset, cfa += 8);
  }
  uint32_t size = has_red_zone ? 0 : frame_size + outgoing_size;
  if (in.module->probes_stack) {
    const uint32_t rest = dropPages(size, cfa);
    cfa += size - rest, size = rest;
  }
  if (size) {
    if (size == 8)
      e.push(lamvil::RAX);
    else if (flags_live_across_blocks)
      e.inst(x86::LEA, 8, lamvil::RSP, Mem{.base = lamvil::RSP, .disp = -int64_t(size)});
    else
      e.aluImm(AluOp::SUB, 8, lamvil::RSP, size);
    if (!has_frame_pointer)
      event(CodeEvent::DefCfaOffset, cfa + size);
  }
  if (has_frame_pointer && frame_align > in.module->stack_align) {
    const bool probes = in.module->probes_stack;
    const lamvil::Reg to = probes ? lamvil::R10 : lamvil::RSP;
    if (probes)
      e.inst(x86::MOVmr, 8, lamvil::RSP, to);
    e.aluImm(AluOp::AND, 8, to, -int64_t(frame_align));
    if (probes)
      e.moveStackTo(to);
  }
  if (!are_saves_known)
    for (unsigned i = 0; i != saved.size(); ++i)
      event(CodeEvent::Offset, offset(i + has_frame_pointer), dwarfNumber(saved[i], /*is_aarch64=*/false));
  are_saves_known = cfa_in_frame = true;
}

// `returns`: the function returns behind it.
void X86Emitter::emitEpilogue(bool returns) {
  uint32_t cfa = 8 + 8 * saved.size();
  uint32_t size = has_red_zone ? 0 : frame_size + outgoing_size;
  if (has_frame_pointer) {
    if (size || in.has_dynamic_stack)
      e.lea(lamvil::RSP, Mem{.base = lamvil::RBP, .disp = -8 * int64_t(saved.size())}, false);
  } else if (size) {
    if (size == 8 && returns)
      e.pop(lamvil::RCX), used_registers.set(X86::RCX);
    else if (flags_live_across_blocks)
      e.inst(x86::LEA, 8, lamvil::RSP, Mem{.base = lamvil::RSP, .disp = size});
    else
      e.aluImm(AluOp::ADD, 8, lamvil::RSP, size);
    event(CodeEvent::DefCfaOffset, cfa);
  }
  for (unsigned i = saved.size(); i--;) {
    e.pop(saved[i]);
    if (!has_frame_pointer)
      event(CodeEvent::DefCfaOffset, cfa -= 8);
  }
  if (has_frame_pointer) {
    e.pop(lamvil::RBP);
    event(CodeEvent::DefCfa, 8, dwarf_rsp);
  }
  cfa_in_frame = false;
}

// The code from here on is reached with or without the frame, whatever the
// code in front has.
void X86Emitter::setCFA(bool in_frame) {
  if (in_frame && !are_saves_known) {
    for (unsigned i = 0; i != saved.size(); ++i)
      event(CodeEvent::Offset, -16 - 8 * int(i + has_frame_pointer), dwarfNumber(saved[i], /*is_aarch64=*/false));
    are_saves_known = true;
  }
  if (in_frame == cfa_in_frame)
    return;
  cfa_in_frame = in_frame;
  if (in_frame && has_frame_pointer)
    event(CodeEvent::DefCfa, 16, dwarf_rbp);
  else
    event(CodeEvent::DefCfa, !in_frame ? 8 : 8 + 8 * saved.size() + (has_red_zone ? 0 : frame_size + outgoing_size),
          dwarf_rsp);
}

//===----------------------------------------------------------------------===//
// Instructions
//===----------------------------------------------------------------------===//

Mem X86Emitter::memOf(const Operation &op, const AddressMode &mode) {
  const ConstantAddress &a = mode.address;
  Mem m{.segment = mode.segment, .reloc = a.relocation, .symbol = a.symbol, .disp = a.offset};
  if (mode.base >= 0)
    m.base = regOf(*op.operands[mode.base]->get());
  if (mode.index >= 0) {
    m.index = regOf(*op.operands[mode.index]->get());
    m.scale = 1 << mode.scale;
  }
  switch (a.symbol_kind) {
  case ConstantAddress::NoSymbol:
    m.reloc = Reloc::None;
    if (m.base == NoReg && m.scale == 1)
      std::swap(m.base, m.index);
    if (m.base == NoReg && m.scale == 2)
      m.base = m.index, m.scale = 1;
    if (m.index == lamvil::RSP)
      std::swap(m.base, m.index);
    return m;
  case ConstantAddress::Global:
    if (a.relocation == Reloc::Abs32S && m.scale == 1)
      std::swap(m.base, m.index);
    else if (a.relocation != Reloc::TPOFF32 && a.relocation != Reloc::Abs32S)
      m.base = RIP;
    return m;
  case ConstantAddress::Constant:
    m.base = RIP;
    m.symbol += first_constant_symbol;
    return m;
  case ConstantAddress::JumpTable:
    if (a.relocation != Reloc::Abs32S)
      m.base = RIP;
    m.symbol = tableSymbol(*a.table_block);
    return m;
  case ConstantAddress::Slot:
    break;
  }
  m.reloc = Reloc::None;
  assert(m.base == NoReg && "register besides the base of the frame");
  const StackObject &x = *a.object;
  uint32_t pushed = 8 * saved.size(), size = has_red_zone ? 0 : frame_size + outgoing_size;
  m.base = lamvil::RSP;
  if (x.has_incoming_offset) {
    m.disp += x.incoming_offset;
    if (in_frame && has_frame_pointer)
      m.base = lamvil::RBP, m.disp += 8;
    else if (in_frame)
      m.disp += size + pushed;
  } else if (!x.has_outgoing_offset) {
    m.disp += object_offsets[x.id];
    if (in.has_dynamic_stack)
      m.base = lamvil::RBP, m.disp -= frame_size + pushed;
    else
      m.disp += has_red_zone ? -int64_t(frame_size) : outgoing_size;
  }
  return m;
}

// Relocations of loads from the GOT that the linker may replace.
static Reloc gotRelocation(const Encoding &enc) {
  bool is_load = enc.byte == 0x8b, is_alu = enc.byte < 0x40 && (enc.byte & 7) == 3, is_jump = enc.byte == 0xff;
  if (enc.map || enc.prefix || !(is_load || is_alu || is_jump || enc.byte == 0x85))
    return Reloc::GOTPCREL;
  return enc.wide ? Reloc::REX_GOTPCRELX : Reloc::GOTPCRELX;
}

// The operands follow from the form and the order of those that the
// description has.
void X86Emitter::encode(const Operation &op, const Encoding &enc) {
  lamvil::Reg regs[4] = {NoReg, NoReg, NoReg, NoReg};
  bool is_byte[4] = {};
  unsigned num_regs = 0, condition = 0;
  bool is_tied = false;
  const Property *address = nullptr, *immediate = nullptr;
  auto add = [&](const OperandSpec &spec, const Value &v) {
    if (spec.is_fixed_reg)
      return;
    assert(num_regs != 4);
    regs[num_regs] = regOf(v);
    is_byte[num_regs++] = spec.reg_or_class == X86::GR8;
  };
  for (const OperandSpec &spec : op.name->specs)
    if (spec.kind == OperandSpec::WriteRegister)
      add(spec, *op.results[spec.index]);
  for (const OperandSpec &spec : op.name->specs) {
    if (spec.kind == OperandSpec::ReadRegister && op.operands[spec.index]->c.tied_to >= 0)
      is_tied = true;
    else if (spec.kind == OperandSpec::ReadRegister)
      add(spec, *op.operands[spec.index]->get());
    else if (spec.kind == OperandSpec::Immediate)
      immediate = &op.props[spec.field];
    else if (spec.kind == OperandSpec::Address)
      address = &op.props[spec.field];
    else if (spec.kind == OperandSpec::ConditionCode)
      condition = op.props[spec.field].condition_code & 15;
  }

  X86Inst i{X86Form::NONE, enc.prefix, enc.map, uint8_t(enc.byte + condition), 0};
  unsigned rex = enc.wide ? 8 : 0, imm_bytes = enc.imm_bytes;
  int64_t imm = immediate ? immediate->integer : 0;
  for (unsigned j = 0; j != num_regs; ++j)
    if (is_byte[j] && regs[j] >= lamvil::RSP && regs[j] <= lamvil::RDI)
      rex |= 0x40;
  if (enc.form == Encoding::Raw || enc.form == Encoding::AddReg) {
    // The register extends the opcode.
    unsigned r = num_regs ? regs[0] : 0;
    if (enc.prefix)
      e.imm(enc.prefix, 1);
    if (rex | r >> 3)
      e.imm(0x40 | rex | r >> 3, 1);
    if (enc.map)
      e.imm(0x0f, 1);
    e.imm(i.byte + (r & 7), 1);
    return e.imm(imm, imm_bytes);
  }

  // Shorter forms for small immediates, and those for rax.
  bool is_digit = enc.form == Encoding::Digit || enc.form == Encoding::DigitMem;
  if (immediate && !immediate->is_address && !enc.map) {
    unsigned bytes = enc.prefix == 0x66 ? 2 : 4;
    bool is_small = bytes == 2 ? int16_t(imm) == int8_t(imm)
                    : enc.wide ? imm == int8_t(imm)
                               : int32_t(imm) == int8_t(imm);
    if ((i.byte == 0x81 || i.byte == 0x69) && is_small) {
      i.byte += 2;
      imm_bytes = 1;
    } else if (enc.form == Encoding::Digit && regs[0] == lamvil::RAX &&
               (i.byte == 0x80 || i.byte == 0x81 || (i.byte >> 1 == 0x7b && !enc.digit_value))) {
      if (enc.prefix)
        e.imm(enc.prefix, 1);
      if (rex)
        e.imm(0x40 | rex, 1);
      e.imm(i.byte >> 1 == 0x7b ? 0xa8 + (i.byte & 1) : enc.digit_value * 8 + 4 + (i.byte & 1), 1);
      return e.imm(imm, imm_bytes);
    } else if (is_digit && i.byte >> 1 == 0x60 && imm == 1) {
      i.byte += 0x10;
      imm_bytes = 0;
    }
  }

  if (enc.data16)
    e.imm(0x66, 1);
  auto number = [](lamvil::Reg r) { return isXMM(r) ? unsigned(r - lamvil::XMM0) : r; };
  bool is_mem = enc.form == Encoding::DestMem || enc.form == Encoding::SrcMem || enc.form == Encoding::DigitMem;
  if (enc.vex && (enc.vex < Encoding::AvxNone || has_avx)) {
    VexFields v{.prefix = enc.prefix, .map = enc.map, .byte = enc.byte, .is_wide = enc.wide};
    const bool is_store = enc.form == Encoding::DestReg;
    unsigned rm = number(regs[is_digit || is_store ? 0 : 1]);
    v.reg = is_digit ? enc.digit_value : number(regs[is_store]);
    if (enc.vex == Encoding::AvxFirst) {
      // The operand that SSE overwrites, or what the instruction leaves in the upper part of the result.
      const unsigned first = number(copied_from != NoReg                   ? copied_from
                                    : is_tied || is_mem || !isXMM(regs[1]) ? regs[0]
                                                                           : regs[1]);
      v.other = is_digit ? number(regs[0]) : first;
      if (is_digit)
        rm = first;
    } else if (is_digit) {
      // blsr has the result there.
      v.other = number(regs[0]), rm = number(regs[1]);
    } else if (enc.vex == Encoding::VexFirst || enc.vex == Encoding::VexMask) {
      v.other = number(regs[1]), rm = number(regs[2]);
    } else if (enc.vex == Encoding::VexLast) {
      v.other = number(regs[is_mem ? 1 : 2]);
    }
    // The opcode of the store has a shorter prefix for movaps xmm0, xmm9.
    if (op.name->opcode == MOpcode::MOVAPSrr && v.reg < 8 && rm >= 8)
      ++v.byte, rm = std::exchange(v.reg, uint8_t(rm));
    is_mem ? e.vex(v, memOf(op, address->address), imm_bytes) : e.vex(v, rm);
    if (enc.vex == Encoding::VexMask)
      e.imm(number(regs[3]) << 4, 1);
    return imm_bytes ? e.imm(imm, imm_bytes) : void();
  }
  if (is_mem) {
    Mem m = memOf(op, address->address);
    if (m.reloc == Reloc::GOTPCREL)
      m.reloc = gotRelocation(enc);
    e.raw(i, rex, is_digit ? enc.digit_value : number(regs[0]), m, imm_bytes, enc.lock);
  } else if (is_digit) {
    // Fences have no operand, and a zero in its place.
    e.raw(i, rex, enc.digit_value, num_regs ? regs[0] : lamvil::RAX);
  } else if (enc.form == Encoding::SrcReg) {
    e.raw(i, rex, number(regs[0]), regs[1]);
  } else {
    e.raw(i, rex, number(regs[1]), regs[0]);
  }
  if (immediate && immediate->is_address) {
    const ConstantAddress &a = immediate->address.address;
    e.fixups.push({e.offset(), a.symbol, a.offset, a.relocation});
  }
  if (imm_bytes)
    e.imm(imm, imm_bytes);
}

// Whether `opc` writes only the low part of an XMM register, and so waits for
// what the rest of it holds.
static bool mergesIntoRegister(MOpcode opc) {
  switch (opc) {
  case MOpcode::CVTSI2SSrr:
  case MOpcode::CVTSI2SDrr:
  case MOpcode::CVTSI642SSrr:
  case MOpcode::CVTSI642SDrr:
  case MOpcode::CVTSI2SSrm:
  case MOpcode::CVTSI2SDrm:
  case MOpcode::CVTSI642SSrm:
  case MOpcode::CVTSI642SDrm:
  case MOpcode::CVTSS2SDrr:
  case MOpcode::CVTSS2SDrm:
  case MOpcode::CVTSD2SSrr:
  case MOpcode::CVTSD2SSrm:
  case MOpcode::SQRTSSr:
  case MOpcode::SQRTSDr:
  case MOpcode::SQRTSSm:
  case MOpcode::SQRTSDm:
  case MOpcode::ROUNDSSri:
  case MOpcode::ROUNDSDri:
    return true;
  default:
    return false;
  }
}

// Whether something behind the current operation reads the flags.
bool X86Emitter::areFlagsLive() {
  const auto &ops = current->operations;
  if (flags_block != current)
    flags_block = current, next_flags = 0;
  // Else what the last search found is still ahead.
  if (next_flags < next_op) {
    auto is_flags = [](const Value *v) { return v->type.isRegister() && v->type.reg == X86::EFLAGS; };
    RegUnits flags = getUnits(X86::EFLAGS);
    for (next_flags = next_op; next_flags != ops.size(); ++next_flags) {
      are_next_flags_read = std::any_of(ops[next_flags]->operands.begin(), ops[next_flags]->operands.end(),
                                        [&](Operand *o) { return is_flags(o->get()); });
      if (are_next_flags_read || getClobberedUnits(*ops[next_flags]).intersects(flags))
        break;
    }
    if (next_flags == ops.size())
      are_next_flags_read = has_live_out_flags[current->number];
  }
  return are_next_flags_read;
}

// Writes `copy` and the instruction of AVX `op` that overwrites the copy as one:
// movaps xmm0, xmm1; addps xmm0, xmm2  =>  vaddps xmm0, xmm1, xmm2
bool X86Emitter::foldVectorCopy(const Operation &copy, const Operation &op) {
  if (!has_avx || copy.name->opcode != MOpcode::MOVAPSrr || op.name->enc.vex != Encoding::AvxFirst)
    return false;
  const lamvil::Reg to = regOf(*copy.results[0]);
  bool overwrites = false;
  for (const Operand *o : op.operands)
    if (o->get()->type.isRegister() && regOf(*o->get()) == to) {
      if (o->c.tied_to < 0)
        return false;
      overwrites = true;
    }
  if (!overwrites)
    return false;
  copied_from = regOf(*copy.operands[0]->get());
  emit(op);
  copied_from = NoReg;
  ++next_op;
  return true;
}

// Writes a copy and the addition or shift `op` in place of it, the operation
// behind it, as one lea.
bool X86Emitter::foldCopy(const Operation &copy, const Operation &op) {
  if (copy.name->opcode != MOpcode::MOV32rr && copy.name->opcode != MOpcode::MOV64rr)
    return false;
  lamvil::Reg to = regOf(*copy.results[0]), from = regOf(*copy.operands[0]->get());
  Mem m{.base = from};
  bool is_wide = op.name->enc.wide;
  int64_t imm = 0;
  if (const OperandSpec *spec = op.name->findSpec(OperandSpec::Immediate)) {
    if (op.props[spec->field].is_address)
      return false;
    imm = op.props[spec->field].integer;
  }
  switch (op.name->opcode) {
  case MOpcode::ADD32rr:
  case MOpcode::ADD64rr:
    m.index = regOf(*op.operands[1]->get());
    if (m.index == to)
      m.index = from;
    // These need a displacement as a base.
    if (m.index == lamvil::RSP || (m.base & 7) == lamvil::RBP)
      std::swap(m.base, m.index);
    break;
  case MOpcode::ADD32ri:
  case MOpcode::ADD64ri32:
    m.disp = int32_t(imm);
    break;
  case MOpcode::SUB32ri:
  case MOpcode::SUB64ri32:
    m.disp = -int64_t(int32_t(imm));
    break;
  case MOpcode::INC32r:
  case MOpcode::INC64r:
    m.disp = 1;
    break;
  case MOpcode::DEC32r:
  case MOpcode::DEC64r:
    m.disp = -1;
    break;
  case MOpcode::SHL32ri:
  case MOpcode::SHL64ri:
    if (imm < 1 || imm > 3)
      return false;
    m.index = from;
    if (imm != 1)
      m.base = NoReg, m.scale = 1 << imm;
    break;
  default:
    return false;
  }
  if ((is_wide && copy.name->opcode != MOpcode::MOV64rr) || regOf(*op.operands[0]->get()) != to ||
      m.disp != int32_t(m.disp) || m.index == lamvil::RSP)
    return false;
  ++next_op;
  if (areFlagsLive()) {
    --next_op;
    return false;
  }
  setLoc(op);
  e.inst(x86::LEA, is_wide ? 8 : 4, to, m);
  return true;
}

// Whether the flags of comparing `x` with `y`, neither of which is negative, have the condition; none if that is no
// order.
static std::optional<bool> holds(unsigned condition, int64_t x, int64_t y) {
  bool result;
  switch (condition & 14) {
  case X86Cond::Below:
  case X86Cond::Less:
  case X86Cond::Sign:
    result = x < y;
    break;
  case X86Cond::Equal:
    result = x == y;
    break;
  case X86Cond::BelowEqual:
  case X86Cond::LessEqual:
    result = x <= y;
    break;
  default:
    return std::nullopt;
  }
  return result != (condition & 1);
}

bool X86Emitter::isCall(const Operation &op) const {
  if (op.name->opcode != MOpcode::INLINE_ASM)
    return true;
  const uint64_t n = op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer;
  const InlineAsm &a = in.module->assembly[uint32_t(n)];
  // Linux marks assembly with calls by an operand for rsp.
  return a.text.find("call") != a.text.npos || std::ranges::any_of(a.operands, [](const InlineAsm::Operand &o) {
           return o.kind == InlineAsm::Operand::StackPointer;
         });
}

// Lets a jump that ends the text of an asm goto be short if it can. It is not removed, as what is patched at run time
// needs the place. `num_labels`: of the asm goto.
void X86Emitter::shortenLastJump(uint32_t num_labels) {
  constexpr uint8_t jmp_rel32 = 0xe9;
  const uint32_t end = buffer.offset();
  if (end < 5 || buffer.code[end - 5] != jmp_rel32 || buffer.fixups.empty())
    return;
  const Fixup jump = buffer.fixups.back();
  const std::span<const AsmLabel> targets = std::span(asm_labels.begin(), asm_labels.end()).last(num_labels);
  const auto to = std::ranges::find(targets, jump.symbol - first_asm_label, &AsmLabel::label);
  // A label behind the jump would have to move with the end.
  if (jump.offset != end - 4 || jump.type != Reloc::PC32 || jump.addend != -4 || to == targets.end() ||
      is_contained(buffer.extras.labels, end))
    return;
  buffer.fixups.shrink(buffer.fixups.size() - 1);
  buffer.code.shrink(end - 5);
  branches.push({.offset = buffer.offset(), .condition = always, .to = to->to, .may_be_patched = true});
  buffer.code.push(0);
}

// Lets the labels of an asm goto be the blocks that the comparison behind it leads to:
//   text; mov $0, %eax; jmp 2f; 1: mov $1, %eax; 2: cmp $1, %eax; je L => text, with 1 at L
bool X86Emitter::foldAsmGoto(const Operation &op, const Operation &compare) {
  if (op.name->opcode != MOpcode::INLINE_ASM)
    return false;
  const uint64_t n = op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer;
  const InlineAsm &a = in.module->assembly[uint32_t(n)];
  const bool is_test = compare.name->opcode == MOpcode::TEST32rr;
  if (!a.num_labels || (!is_test && compare.name->opcode != MOpcode::CMP32ri))
    return false;
  // An operand that is stored behind the text would be left out at the labels.
  for (const InlineAsm::Operand &o : a.operands)
    if ((o.is_written || o.kind == InlineAsm::Operand::Flag) && !o.result)
      return false;
  const Value &number = *compare.operands[0]->get();
  if (number.getDefiningOperation() != &op || number.getNumUses() != 1u + is_test ||
      (is_test && compare.operands[1]->get() != &number) ||
      regOf(number) != assignAsmRegisters(a, asmConstantsOf(in, n)).regs.back())
    return false;
  const Property *const other =
      is_test ? nullptr : &compare.props[compare.name->findSpec(OperandSpec::Immediate)->field];
  const int64_t limit = other ? int32_t(other->integer) : 0;
  const Operand *const use = compare.results.back()->getSingleUse();
  Operation &branch = *current->operations.back();
  if ((other && other->is_address) || limit < 0 || !use || use->getOperation() != &branch ||
      branch.name->shape != ControlFlow::Conditional)
    return false;
  for (size_t i = next_op + 1; i + 1 < current->operations.size(); ++i)
    if (!current->operations[i]->hasTrait(Trait::NoCode))
      return false;
  const unsigned condition = *getTestedCondition(branch);
  if (condition > 15 || !holds(condition, 0, limit))
    return false;
  auto target = [&](uint32_t i) { return forwards[current->outs[!*holds(condition, i, limit)]->dest->number]; };
  // Then the terminator is no conditional jump.
  if (forwards[current->outs[0]->dest->number] == forwards[current->outs[1]->dest->number])
    return false;
  for (uint32_t i = 0; i != a.num_labels; ++i)
    asm_labels.push({buffer.extras.labels.size() + i, target(i + 1)->number});
  setLoc(op);
  emitAssembly(op, /*leaves_labels=*/true);
  shortenLastJump(a.num_labels);
  behind_asm = target(0);
  ++next_op;
  return true;
}

// Writes a lea into one of its registers as an addition.
bool X86Emitter::shrinkLea(const Operation &op) {
  Mem m = memOf(op, op.props[op.name->findSpec(OperandSpec::Address)->field].address);
  lamvil::Reg to = regOf(*op.results[0]);
  unsigned size = op.name->enc.wide ? 8 : 4;
  if (m.index == to)
    std::swap(m.base, m.index);
  if (m.reloc != Reloc::None || m.base != to || m.scale != 1 || (m.index == NoReg) == !m.disp || areFlagsLive())
    return false;
  if (m.disp)
    e.aluImm(AluOp::ADD, size, to, m.disp);
  else
    e.alu(AluOp::ADD, size, to, m.index);
  return true;
}

void X86Emitter::emit(const Operation &op) {
  MOpcode opc = op.name->opcode;
  if (opc == MOpcode::NONE || op.hasTrait(Trait::NoCode))
    return;
  setLoc(op);
  if (op.hasTrait(Trait::Call))
    return emitCall(op);
  makeOutgoing(op);
  auto clear = [&](lamvil::Reg r) { e.inst(x86::XORPS, 4, r, r); };
  switch (opc) {
  case MOpcode::MOV32r0:
    return e.alu(AluOp::XOR, 4, regOf(*op.results[0]), regOf(*op.results[0]));
  case MOpcode::V_SETALLONES:
    return e.inst(x86::PCMPEQD, 4, regOf(*op.results[0]), regOf(*op.results[0]));
  case MOpcode::V_SET0:
  case MOpcode::FsFLD0SS:
  case MOpcode::FsFLD0SD:
    return clear(regOf(*op.results[0]));
  case MOpcode::MOV32ri:
    if (const Property &v = op.props[op.name->findSpec(OperandSpec::Immediate)->field];
        !v.integer && !v.is_address && !areFlagsLive())
      return e.alu(AluOp::XOR, 4, regOf(*op.results[0]), regOf(*op.results[0]));
    break;
  case MOpcode::LEA64_32r:
    if (shrinkLea(op))
      return;
    break;
  case MOpcode::LEA64r:
    if (!shrinkLea(op))
      e.lea(regOf(*op.results[0]), memOf(op, op.props[op.name->findSpec(OperandSpec::Address)->field].address),
            in.module->target.hasLowAddresses());
    return;
  case MOpcode::SETCC32r:
    return e.setcc(CC(op.props[0].condition_code & 15), regOf(*op.results[0]));
  case MOpcode::VASTART_SAVE_XMM_REGS:
    return saveVarargs(op);
  case MOpcode::MOV64rr:
    if (!in.module->probes_stack || regOf(*op.results[0]) != lamvil::RSP)
      break;
    if (areFlagsLive())
      failure = "flags behind an alloca with probes";
    return e.moveStackTo(regOf(*op.operands[0]->get()));
  case MOpcode::MOVSX64rr32:
    if (regOf(*op.results[0]) != lamvil::RAX || regOf(*op.operands[0]->get()) != lamvil::RAX)
      break;
    return e.inst(x86::CLTQ);
  case MOpcode::JMP64r:
    // notrack: a jump table leads only to blocks of this function, which have no endbr64.
    if (in.module->tracksBranches())
      e.imm(0x3e, 1);
    encode(op, op.name->enc);
    if (in.module->hardens_jumps)
      e.inst(x86::INT3);
    return;
  default:
    break;
  }
  if (mergesIntoRegister(opc)) {
    lamvil::Reg to = NoReg;
    for (Value *v : op.results)
      if (v->type.isRegister() && v->type.reg != X86::EFLAGS)
        to = regOf(*v);
    bool reads = false;
    for (Operand *o : op.operands)
      if (o->get()->type.isRegister())
        // AVX takes the rest from the source.
        reads |= o->get()->type.reg == registerOf(to) || (has_avx && isXMM(regOf(*o->get())));
    if (!reads) {
      clear(to);
      values.overwrite(to, buffer.offset());
    }
  }
  assert(op.name->enc.form != Encoding::Special && "opcode without an encoding");
  encode(op, op.name->enc);
}

void X86Emitter::emitAssembly(const Operation &op, bool leaves_labels) {
  const Mem block = memOf(op, op.props[op.name->findSpec(OperandSpec::Address)->field].address);
  const uint64_t n = op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer;
  const InlineAsm &a = in.module->assembly[uint32_t(n)];
  if (std::string error = encodeInlineAsm(*in.module, e, a, block, asmConstantsOf(in, n), leaves_labels);
      !error.empty())
    failure = "inline asm: " + error;
}

void X86Emitter::emitCall(const Operation &op) {
  // TODO: calls that do not throw need no entry.
  bool is_invoke = op.name->shape == ControlFlow::Invoke;
  if (is_invoke)
    event(CodeEvent::Invoke, padFor(*op.parent->outs[1]->dest));
  switch (op.name->opcode) {
  case MOpcode::TLS_addr64: {
    // The linker replaces exactly these bytes.
    static constexpr uint8_t prefix[] = {0x66, 0x66, 0x48};
    Mem m = memOf(op, op.props[op.name->findSpec(OperandSpec::Address)->field].address);
    m.reloc = Reloc::TLSGD;
    e.bytes(std::span(prefix, 1));
    e.inst(x86::LEA, 8, lamvil::RDI, m);
    e.bytes(prefix);
    return e.branch(true, in.tls_get_addr);
  }
  case MOpcode::INLINE_ASM:
    return emitAssembly(op, /*leaves_labels=*/false);
  case MOpcode::CALL64pcrel32:
  case MOpcode::CALL64pcrel32_INVOKE:
    if (!is_invoke)
      event(CodeEvent::Throw);
    branchToCallee(op, true);
    break;
  case MOpcode::CALL64r:
  case MOpcode::CALL64r_INVOKE:
    if (!is_invoke)
      event(CodeEvent::Throw);
    branchToRegister(op, true);
    break;
  case MOpcode::CALL64m_INVOKE:
    encode(op, getOperation(MOpcode::CALL64m).enc);
    break;
  default:
    event(CodeEvent::Throw);
    encode(op, op.name->enc);
    break;
  }
  values.call(op, buffer.offset());
  if (is_invoke)
    event(CodeEvent::InvokeEnd);
  else if (outgoing)
    moveStackPointer(outgoing);
  outgoing = 0;
}

// Stores the registers with floating-point arguments if al says that there are
// any.
void X86Emitter::saveVarargs(const Operation &op) {
  e.inst(x86::TESTmr, 1, lamvil::RAX, lamvil::RAX);
  uint32_t jump = e.offset();
  e.imm(0x74, 2);
  Mem m = memOf(op, op.props[op.name->findSpec(OperandSpec::Address)->field].address);
  for (Operand *o : op.operands)
    if (Value *v = o->get(); v->type.isRegister() && v->type.reg >= X86::XMM0 && v->type.reg <= X86::XMM15) {
      e.inst(x86::MOVAPSmr, 4, regOf(*v), m);
      m.disp += 16;
    }
  e.code[jump + 1] = e.offset() - jump - 2;
}

//===----------------------------------------------------------------------===//
// Branches
//===----------------------------------------------------------------------===//

void X86Emitter::emitConditional(Operation &op, Block &taken, Block &other, Block *next) {
  if (behind_asm)
    return jump(*std::exchange(behind_asm, nullptr), next);
  unsigned condition = *getTestedCondition(op);
  if (condition & X86Cond::FloatParity) {
    // Not equal or unordered.
    branch(X86Cond::NotEqual, taken);
    if (&taken == next)
      return branch(X86Cond::NotParity, other);
    branch(X86Cond::Parity, taken);
    return jump(other, next);
  }
  if (&taken == next)
    return branch((condition & 15) ^ 1, other);
  branch(condition & 15, taken);
  return jump(other, next);
}

void X86Emitter::branchToCallee(const Operation &op, bool is_call) {
  const uint32_t symbol = op.props[op.name->findSpec(OperandSpec::CallTarget)->field].address.address.symbol;
  if (symbol == notrack_callee)
    return emitIndirectBranch(e, *in.module, is_call, R11, /*is_notrack=*/true);
  e.branch(is_call, symbol);
}

void X86Emitter::branchToRegister(const Operation &op, bool is_call) {
  // Others are rsp and the like.
  const OperandSpec *callee = find_if(
      op.name->specs, [](const OperandSpec &x) { return x.kind == OperandSpec::ReadRegister && !x.is_fixed_reg; });
  emitIndirectBranch(e, *in.module, is_call, regOf(*op.operands[callee->index]->get()), /*is_notrack=*/false);
}

void X86Emitter::emitReturn(const Operation &op) {
  if (in.module->zeroed_registers != ZeroedRegisters::None) {
    RegUnits kept = traits.callee_saved | getUnits(X86::RSP);
    // The edge to the exit has the results.
    for (const Operand *o : op.parent->outs[0]->operands)
      if (const Value *v = o->get(); v->type.isRegister())
        kept |= getUnits(v->type.reg);
    const PhysReg last = in.module->zeroed_registers == ZeroedRegisters::All ? X86::XMM15 : X86::R15;
    for (PhysReg r = X86::RAX; r <= last; ++r)
      if (used_registers.test(r) && !kept.test(r))
        e.zero(encodingOf(r));
  }
  lamvil::emitReturn(e, *in.module);
}

void X86Emitter::emitExit(const Operation &op) {
  switch (op.name->opcode) {
  case MOpcode::RET:
    return emitReturn(op);
  case MOpcode::TCRETURNdi64:
    return branchToCallee(op, false);
  case MOpcode::TCRETURNri64:
    return branchToRegister(op, false);
  default:
    encode(op, {.form = Encoding::DigitMem, .byte = 0xff, .digit_value = 4});
    if (in.module->hardens_jumps)
      e.inst(x86::INT3);
  }
}

void X86Emitter::writeBranch(const Branch &b, int32_t distance) {
  uint8_t bytes[6];
  unsigned size = 0;
  if (b.is_long && b.condition != always)
    bytes[size++] = 0x0f;
  bytes[size++] = b.condition == always ? (b.is_long ? 0xe9 : 0xeb) : (b.is_long ? 0x80 : 0x70) + b.condition;
  memcpy(bytes + size, &distance, b.is_long ? 4 : 1);
  size += b.is_long ? 4 : 1;
  out.bytes.append(std::span<const uint8_t>(bytes, size));
}

void X86Emitter::appendNops(uint32_t size) {
  static constexpr uint8_t nops[][9] = {{0x90},
                                        {0x66, 0x90},
                                        {0x0f, 0x1f, 0x00},
                                        {0x0f, 0x1f, 0x40, 0x00},
                                        {0x0f, 0x1f, 0x44, 0x00, 0x00},
                                        {0x66, 0x0f, 0x1f, 0x44, 0x00, 0x00},
                                        {0x0f, 0x1f, 0x80, 0x00, 0x00, 0x00, 0x00},
                                        {0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00},
                                        {0x66, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00}};
  for (uint32_t i; size; size -= i) {
    i = std::min(size, 9u);
    out.bytes.append(std::span(nops[i - 1], i));
  }
}

static RegUnits calleeSaved(CallConv convention) {
  if (convention == CallConv::PreserveNone)
    return getUnits(X86::RBP);
  RegUnits units;
  for (PhysReg r : {X86::RBX, X86::RBP, X86::R12, X86::R13, X86::R14, X86::R15})
    units |= getUnits(r);
  return units;
}

// See Emitter::Traits::get_base.
static const Operand *getBase(const Operation &op, int64_t &addend) {
  switch (op.name->opcode) {
  case MOpcode::INC32r:
  case MOpcode::INC64r:
    addend = 1;
    return op.operands[0];
  case MOpcode::DEC32r:
  case MOpcode::DEC64r:
    addend = -1;
    return op.operands[0];
  case MOpcode::ADD32ri:
  case MOpcode::ADD64ri32:
  case MOpcode::SUB32ri:
  case MOpcode::SUB64ri32: {
    const bool is_add = op.name->opcode == MOpcode::ADD32ri || op.name->opcode == MOpcode::ADD64ri32;
    addend = int32_t(op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer);
    addend = is_add ? addend : -addend;
    return op.operands[0];
  }
  case MOpcode::LEA64_32r:
  case MOpcode::LEA64r: {
    const AddressMode &mode = op.props[op.name->findSpec(OperandSpec::Address)->field].address;
    addend = mode.address.offset;
    const bool has_others = mode.index >= 0 || mode.segment != Segment::None || mode.address.object ||
                            mode.address.symbol_kind != ConstantAddress::NoSymbol;
    return mode.base < 0 || has_others ? nullptr : op.operands[mode.base];
  }
  default:
    return nullptr;
  }
}

X86Emitter::X86Emitter(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info,
                       FunctionCode &out, const RegisterMoves &moves)
    : Emitter(in, f, cfg, info, out, e,
              {.callee_saved = calleeSaved(in.convention),
               .flags = X86::EFLAGS,
               .frame_align = 8,
               .aligns_loops = true,
               .moves = moves,
               .number = [](PhysReg r) { return r < X86::EFLAGS ? encodingOf(r) : NoReg; },
               .get_constant =
                   [](const Operation &op, uint64_t &constant) {
                     const MOpcode opc = op.name->opcode;
                     constant = 0;
                     return opc == MOpcode::FsFLD0SS || opc == MOpcode::FsFLD0SD ||
                            getX86RegisterConstant(op, constant);
                   },
               .address = MOpcode::LEA64r,
               .get_base = getBase}) {}

uint32_t X86Emitter::chooseSaved(const RegUnits &used) {
  for (lamvil::Reg r : callee_saved)
    if (used.test(registerOf(r)) && !(r == lamvil::RBP && has_frame_pointer))
      saved.push_back(r);
  saves_registers = !saved.empty();
  // The return address is above.
  return 8 + 8 * (saved.size() + has_frame_pointer);
}

std::string X86Generator::emit(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info,
                               FunctionCode &out) const {
  return X86Emitter(in, f, cfg, info, out, traits.moves).run();
}
} // namespace lamvil::mir
