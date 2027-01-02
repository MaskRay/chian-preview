//===- X86DirectCodeGen.cpp - Frame, branches and calls -------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// The instructions are in DirectSelect.cpp.
#include "Target/X86/X86DirectCodeGen.h"

namespace lamvil {
// R8 to R11 need a prefix in instructions of 32 bits. RSI and RDI are mostly needed for arguments.
constexpr Reg gp_order[] = {RAX, RCX, RDX, R10, R11, R9, R8, RSI, RDI};
constexpr Reg fp_order[] = {XMM0 + 7, XMM0 + 6, XMM0 + 5,  XMM0 + 4,  XMM0 + 3,  XMM0 + 2,  XMM0 + 1,  XMM0,
                            XMM0 + 8, XMM0 + 9, XMM0 + 10, XMM0 + 11, XMM0 + 12, XMM0 + 13, XMM0 + 14, XMM0 + 15};
constexpr Reg callee_saved[] = {RBX, R12, R13, R14, R15};
constexpr DirectCodeGen::SpecialRegs X86DirectCodeGen::special_regs = {
    .gp_order = gp_order,
    .fp_order = fp_order,
    .frame = RBP,
    .stack = RSP,
    .callee = R11,
    .preserve_none_callee = RBX,
    .num_fp_args = RAX,
    .exception = RAX,
    .selector = RDX,
    .resumed = RDI,
    .sret_result = RAX,
    .callee_saved = callee_saved,
    .ms_callee_saved = ms_callee_saved,
};

X86DirectCodeGen::Addr X86DirectCodeGen::symbolAddress(uint32_t symbol, int64_t offset) {
  const SymbolInfo &s = m.symbols[symbol];
  Addr a;
  if (s.tls != TLSModel::None)
    fail("thread-local variable");
  a.mem = {.base = RIP, .reloc = Reloc::PC32, .symbol = symbol, .disp = offset};
  // An address far from the object may be out of the reach of a relocation.
  bool is_near = offset > -(1 << 24) && offset < 1 << 24;
  if (s.is_dso_local && is_near)
    return a;
  RegLock r = allocGP();
  if (!s.is_dso_local)
    a.mem.reloc = Reloc::REX_GOTPCRELX;
  a.mem.disp = 0;
  s.is_dso_local ? lea(r, a.mem) : e.inst(x86::MOVrm, 8, r, a.mem);
  if (!isInt32(offset)) {
    RegLock d = allocGP();
    e.movImm(d, offset);
    e.alu(AluOp::ADD, 8, r, d);
    offset = 0;
  }
  a = Addr::reg(std::move(r));
  a.mem.disp = offset;
  return a;
}

//===----------------------------------------------------------------------===//
// Branches
//===----------------------------------------------------------------------===//

uint32_t X86DirectCodeGen::jump(BlockId b) {
  static constexpr uint8_t jmp[] = {0xe9, 0, 0, 0, 0};
  const uint32_t i = addBranch(b, /*is_conditional=*/false);
  e.bytes(jmp);
  valueEvent(ValueEvent::End);
  return i;
}

uint32_t X86DirectCodeGen::jumpOn(uint8_t cc, BlockId b) {
  const uint8_t jcc[] = {0x0f, uint8_t(0x80 | cc), 0, 0, 0, 0};
  const uint32_t i = addBranch(b, /*is_conditional=*/true);
  e.bytes(jcc);
  return i;
}

void X86DirectCodeGen::call(Reg callee, uint32_t symbol, bool is_notrack) {
  if (callee != NoReg)
    emitIndirectBranch(e, m, true, callee, is_notrack);
  else if (m.symbols[symbol].no_plt)
    e.inst(x86::CALL, 8, Mem{.base = RIP, .reloc = Reloc::GOTPCRELX, .symbol = symbol});
  else
    e.branch(/*is_call=*/true, symbol);
}

void X86DirectCodeGen::copyByVal(const Addr &dst, OpId v, uint64_t size) {
  if (size <= 256)
    return copyMemory(dst, address(v), size);
  static constexpr uint8_t rep_movsq[] = {0xf3, 0x48, 0xa5};
  RegLock from = useIn(v, 0, RSI), to = claim(RDI), count = claim(RCX);
  lea(to, dst.mem);
  e.movImm(count, alignTo(size, 8) / 8);
  e.bytes(rep_movsq);
}

void X86DirectCodeGen::loadX87Results(OpId v) {
  std::span<const ABIPart> parts = resultsOf(sig);
  for (size_t i = parts.size(); i-- && parts[i].is_x87;)
    e.inst(x86::FLDt, 4, valueAddress(v).at(16 * parts[i].part));
}

void X86DirectCodeGen::storeX87Result(OpId op, const ABIPart &p) {
  if (values[op].uses || values[op].is_global)
    e.inst(x86::FSTPt, 4, frame(slotFor(op)).at(16 * p.part));
  else
    e.inst(x86::FSTP0);
}

//===----------------------------------------------------------------------===//
// First walk
//===----------------------------------------------------------------------===//

// Whether `user` takes the value of `load` as a memory operand.
bool X86DirectCodeGen::foldsLoad(OpId user, OpId load) {
  const ValueTy &ty = typeOf(load);
  if (!ty.isScalar() || !ty.parts[0].hasExactSize())
    return false;
  const Op &def = (*f)[user];
  switch (def.opc) {
  case Opcode::ICmp:
    // The compare must not move past another op either.
    return !defersCompare(user) || (*f->uses(user)).user == f->next(user);
  case Opcode::SExt:
    return typeOf(user).isScalar();
  case Opcode::Add:
  case Opcode::Sub:
  case Opcode::Mul:
  case Opcode::And:
  case Opcode::Or:
  case Opcode::Xor:
  case Opcode::FAdd:
  case Opcode::FSub:
  case Opcode::FMul:
  case Opcode::FDiv:
    return ty.parts[0].size >= 4 && f->operand(user, 1) == load && m.types[def.type].kind != TypeKind::Vector;
  default:
    return false;
  }
}

//===----------------------------------------------------------------------===//
// Frame
//===----------------------------------------------------------------------===//

void X86DirectCodeGen::markJumpTarget() {
  if (m.tracksBranches())
    e.inst(x86::ENDBR64);
}

void X86DirectCodeGen::prologue() {
  if (!info->is_only_called && !info->no_cf_check)
    markJumpTarget();
  if (info->calls_fentry)
    e.branch(/*is_call=*/true, m.fentry);
  e.push(RBP);
  event(CodeEvent::DefCfaOffset, 16);
  event(CodeEvent::Offset, -16, dwarf_rbp);
  move(RBP, RSP);
  event(CodeEvent::DefCfaRegister, 0, dwarf_rbp);
  // finish() sets the frame size.
  restore_rsp.clear();
  drop_pages = offset();
  if (m.probes_stack) {
    e.inst(x86::LEA, 8, R10, Mem{.base = RSP, .disp = INT32_MIN});
    e.dropPagesTo(R10);
  }
  sub_rsp = offset();
  e.instImm({X86Form::MI, 0, 0, 0x81, uint8_t(AluOp::SUB)}, 8, NoReg, RSP, 0);
  if (stack_align > m.stack_align && m.probes_stack) {
    move(R10, RSP);
    e.aluImm(AluOp::AND, 8, R10, -int64_t(stack_align));
    e.moveStackTo(R10);
  } else if (stack_align > m.stack_align) {
    e.aluImm(AluOp::AND, 8, RSP, -int64_t(stack_align));
  }
  if (m.abis[info->abi].is_vararg) {
    reg_save_area = allocFrame(176, 16);
    for (unsigned i = 0; i != std::size(arg_gp); ++i)
      store(arg_gp[i], i64, frame(reg_save_area + 8 * i).mem);
    if (m.no_sse)
      return;
    e.inst(x86::TESTmr, 1, RAX, RAX);
    uint32_t skip = jumpIf({Cond::One, CC::E}, BlockId::None);
    // With -mstack-alignment=8, rbp is not always a multiple of 16.
    for (unsigned i = 0; i != 8; ++i)
      e.inst(x86::MOVUPSmr, 4, XMM0 + i, frame(reg_save_area + 48 + 16 * i).mem);
    bindBranches(skip, skip + 1);
  }
}

// The registers of what it returns or passes are locked.
void X86DirectCodeGen::epilogue(Reg callee, bool is_notrack) {
  restore_rsp.push(offset());
  // leave is slower.
  move(RSP, RBP);
  e.pop(RBP);
  event(CodeEvent::DefCfa, 8, dwarf_rsp);
  if (callee != NoReg)
    emitIndirectBranch(e, m, false, callee, is_notrack);
  else {
    // Any register may have been used.
    if (m.zeroed_registers != ZeroedRegisters::None)
      for (Reg r : {RAX, RCX, RDX, RSI, RDI, R8, R9, R10, R11})
        if (!(used & bit(r)))
          e.zero(r);
    if (m.zeroed_registers == ZeroedRegisters::All && !m.no_sse)
      for (Reg r = XMM0; r != XMM0 + 16; ++r)
        if (!(used & bit(r)))
          e.zero(r);
    emitReturn(e, m);
  }
  if (next_block != BlockId::None)
    event(CodeEvent::DefCfa, 16, dwarf_rbp);
}

// Resolves the branches after removing the ranges drops (offset and size, by
// increasing offset). As in an assembler, every jump starts short, and those
// whose target is out of range grow until there is none.
void X86DirectCodeGen::relax(std::span<const CodeRange> drops) {
  // Bytes to remove that end at end: a dropped range, or the bytes that the
  // short form of a jump saves.
  struct Cut {
    uint32_t end, size;
  };
  OwnedVec<Cut> cuts;
  OwnedVec<uint32_t> cut_of, target_cut, removed;
  auto length = [](const Branch &b) { return b.is_conditional ? 6 : 5; };
  for (const Branch &b : branches) {
    for (; !drops.empty() && drops[0].begin <= b.pos; drops = drops.subspan(1))
      cuts.push({drops[0].begin + drops[0].size, drops[0].size});
    cut_of.push(cuts.size());
    cuts.push({b.pos + length(b), uint32_t(length(b)) - 2});
  }
  for (auto [pos, size] : drops)
    cuts.push({pos + size, size});
  if (cuts.empty())
    return;
  // The number of cuts up to an offset.
  auto cuts_before = [&](uint32_t offset) -> uint32_t {
    return std::partition_point(cuts.begin(), cuts.end(), [&](const Cut &c) { return c.end <= offset; }) - cuts.begin();
  };
  for (Branch &b : branches) {
    if (b.block != BlockId::None)
      b.target = block_offsets[b.block];
    target_cut.push(cuts_before(b.target));
  }
  // The bytes removed by the first n cuts.
  removed.assign(cuts.size() + 1, 0);
  for (bool changed = true; changed;) {
    changed = false;
    for (uint32_t i = 0; i != cuts.size(); ++i)
      removed[i + 1] = removed[i] + cuts[i].size;
    for (uint32_t i = 0; i != branches.size(); ++i) {
      Cut &c = cuts[cut_of[i]];
      int64_t distance = int64_t(branches[i].target - removed[target_cut[i]]) - int64_t(c.end - removed[cut_of[i] + 1]);
      if (c.size && distance != int8_t(distance)) {
        c.size = 0;
        changed = true;
      }
    }
  }

  uint8_t *code = e.code.begin();
  for (uint32_t i = 0; i != branches.size(); ++i) {
    const Branch &b = branches[i];
    const Cut &c = cuts[cut_of[i]];
    int32_t distance = (b.target - removed[target_cut[i]]) - (c.end - removed[cut_of[i] + 1]);
    if (c.size) {
      // jmp rel32 (E9 cd) becomes EB cb; jcc rel32 (0F 8x cd) becomes 7x cb.
      code[b.pos] = b.is_conditional ? 0x70 | (code[b.pos + 1] & 0xf) : 0xeb;
      code[b.pos + 1] = distance;
    } else {
      memcpy(&code[c.end - 4], &distance, 4);
    }
  }

  uint8_t *dst = code;
  uint32_t src = 0;
  for (const Cut &c : cuts) {
    dst = std::copy(code + src, code + c.end - c.size, dst);
    src = c.end;
  }
  dst = std::copy(code + src, e.code.end(), dst);
  e.code.shrink(dst - code);

  uint32_t cur = 0;
  auto new_offset = [&](uint32_t offset) {
    while (cur != cuts.size() && cuts[cur].end <= offset)
      ++cur;
    return offset - removed[cur];
  };
  for (CodeEvent &x : *events)
    x.offset = new_offset(x.offset);
  cur = 0;
  for (ValueEvent &x : history.events)
    x.offset = new_offset(x.offset);
  cur = 0;
  for (Fixup &x : e.fixups)
    x.offset = new_offset(x.offset);
  cur = 0;
  for (uint32_t &x : e.extras.labels)
    x = new_offset(x);
}

void X86DirectCodeGen::finish() {
  if (frame_size + max_call_frame > 1u << 30)
    return fail("frame size");
  const uint32_t area = alignTo(max_call_frame, stack_align);
  for (uint32_t pos : alloca_sums)
    memcpy(&e.code[pos], &area, 4);
  uint32_t total = alignTo(frame_size + area, 16);
  // A leaf function with a small frame uses the red zone.
  if (!has_calls && !has_dynamic_stack && total <= 128 && !info->no_red_zone)
    total = 0;
  // Offsets and sizes of the code to remove.
  OwnedVec<CodeRange> drops;
  uint8_t *sub = &e.code[sub_rsp];
  const uint32_t rest = m.probes_stack ? total % X86Encoder::stack_page : total;
  if (total != rest) {
    // lea r10, [rsp + disp32]
    const int32_t pages = int32_t(rest) - int32_t(total);
    memcpy(&e.code[drop_pages + 4], &pages, 4);
  } else if (m.probes_stack) {
    drops.push({drop_pages, sub_rsp - drop_pages});
  }
  if (!total) {
    drops.push({sub_rsp, 7});
    // rsp already equals rbp.
    if (!has_dynamic_stack)
      for (uint32_t offset : restore_rsp)
        drops.push({offset, 3});
  } else if (rest <= 127) {
    // sub rsp, imm32 (48 81 EC id) becomes sub rsp, imm8 (48 83 EC ib).
    sub[1] = 0x83;
    sub[3] = rest;
    drops.push({sub_rsp + 4, 3});
  } else {
    memcpy(sub + 3, &rest, 4);
  }
  relax({drops.begin(), drops.size()});
}
} // namespace lamvil
