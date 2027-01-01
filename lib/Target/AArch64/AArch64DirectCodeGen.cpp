//===- AArch64DirectCodeGen.cpp - Memory, frame, branches and calls -------===//
// The instructions are in DirectSelect.cpp.
#include "Target/AArch64/AArch64DirectCodeGen.h"

namespace lamvil {
using namespace a64;

// Not x16 and x17, which the encoder uses, and x18, which belongs to the system.
constexpr Reg gp_order[] = {9, 10, 11, 12, 13, 14, 15, 8, 7, 6, 5, 4, 3, 2, 1, 0};
constexpr Reg fp_order[] = {V0 + 16, V0 + 17, V0 + 18, V0 + 19, V0 + 20, V0 + 21, V0 + 22, V0 + 23,
                            V0 + 24, V0 + 25, V0 + 26, V0 + 27, V0 + 28, V0 + 29, V0 + 30, V0 + 31,
                            V0 + 7,  V0 + 6,  V0 + 5,  V0 + 4,  V0 + 3,  V0 + 2,  V0 + 1,  V0};
constexpr Reg callee_saved[] = {19, 20,     21,     22,      23,      24,      25,      26,      27,
                                28, V0 + 8, V0 + 9, V0 + 10, V0 + 11, V0 + 12, V0 + 13, V0 + 14, V0 + 15};
constexpr DirectCodeGen::SpecialRegs AArch64DirectCodeGen::special_regs = {
    .gp_order = gp_order,
    .fp_order = fp_order,
    .frame = X29,
    .stack = SP,
    .callee = X9,
    .preserve_none_callee = X9,
    .num_fp_args = NoReg,
    .exception = X0,
    .selector = X1,
    .resumed = X0,
    .sret_result = NoReg,
    .callee_saved = callee_saved,
};

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

DirectCodeGen::Addr AArch64DirectCodeGen::symbolAddress(uint32_t symbol, int64_t offset) {
  const SymbolInfo &s = m.symbols[symbol];
  if (s.tls != TLSModel::None)
    fail("thread-local variable");
  // The addend of a relocation has 24 bits in Mach-O.
  const bool is_near = offset >= -(1 << 23) && offset < 1 << 23;
  if (s.is_dso_local && is_near)
    return Addr(Mem{.reloc = Reloc::PageOff12, .symbol = symbol, .disp = offset});
  RegLock r = allocGP();
  if (s.is_dso_local) {
    e.symbolAddress(r, symbol, 0);
  } else {
    e.symbolPage(r, symbol, 0, Reloc::GotPage21);
    e.access(Access::Load, r, 8, Mem{.base = r, .reloc = Reloc::GotPageOff12, .symbol = symbol});
  }
  Addr a = Addr::reg(std::move(r));
  a.mem.disp = offset;
  return a;
}

Mem AArch64DirectCodeGen::legalize(const Mem &a, unsigned size) {
  if (a.reloc != Reloc::None) {
    const SymbolInfo &s = m.symbols[a.symbol];
    // The offset in the page is scaled by the size.
    if (s.is_object && !((uint64_t(1) << s.align | uint64_t(a.disp)) & (size - 1))) {
      e.symbolPage(X16, a.symbol, a.disp, Reloc::Page21);
      Mem page = a;
      page.base = X16;
      return page;
    }
    e.symbolAddress(X16, a.symbol, a.disp);
    return Mem{.base = X16};
  }
  uses_frame |= a.base == X29;
  if (AArch64Encoder::isValid(a, size))
    return a;
  Mem sum = a;
  if (a.index != NoReg) {
    e.shifted(ADD, true, X16, a.base, a.index, std::countr_zero(a.scale));
    sum = Mem{.base = X16, .disp = a.disp};
    if (AArch64Encoder::isValid(sum, size))
      return sum;
  }
  e.instImm(ADD, true, X16, sum.base, sum.disp);
  return Mem{.base = X16};
}

void AArch64DirectCodeGen::access(Access kind, Reg r, unsigned size, const Mem &a) {
  if (a.base == X29 && a.index == NoReg && a.disp < -256 && !(a.disp & (size - 1)) && !has_dynamic_stack &&
      !has_far_frame) {
    frame_accesses.push({offset(), int32_t(a.disp), uint8_t(std::countr_zero(size))});
    return e.access(kind, r, size, Mem{.base = SP});
  }
  e.access(kind, r, size, legalize(a, size));
}

Reg AArch64DirectCodeGen::addressIn(const Mem &a) {
  if (a.reloc == Reloc::None && a.index == NoReg && !a.disp)
    return a.base;
  lea(X16, a);
  return X16;
}

void AArch64DirectCodeGen::load(Reg r, PartTy ty, const Mem &a) {
  if (std::has_single_bit(ty.size))
    return access(Access::Load, r, ty.size, a);
  // Sizes such as 3 and 6 in pieces.
  const Reg base = addressIn(a);
  unsigned done = std::bit_floor(ty.size);
  // `r` may be the base.
  e.access(Access::Load, X17, done, Mem{.base = base});
  if (base != X16)
    move(X16, base);
  move(r, X17);
  while (done != ty.size) {
    const unsigned n = std::bit_floor(uint8_t(ty.size - done));
    e.access(Access::Load, X17, n, Mem{.base = X16, .disp = done});
    e.shifted(ORR, true, r, r, X17, 8 * done);
    done += n;
  }
}

void AArch64DirectCodeGen::store(Reg r, PartTy ty, const Mem &a) {
  if (std::has_single_bit(ty.size))
    return access(Access::Store, r, ty.size, a);
  const Reg base = addressIn(a);
  unsigned done = std::bit_floor(ty.size);
  e.access(Access::Store, r, done, Mem{.base = base});
  while (done != ty.size) {
    const unsigned n = std::bit_floor(uint8_t(ty.size - done));
    e.bitfield(/*is_signed=*/false, true, X17, r, 8 * done, 64 - 8 * done);
    e.access(Access::Store, X17, n, Mem{.base = base, .disp = done});
    done += n;
  }
}

bool AArch64DirectCodeGen::storeImm(int64_t imm, PartTy ty, const Mem &a) {
  if (imm || !std::has_single_bit(ty.size) || ty.size > 8)
    return false;
  access(Access::Store, XZR, ty.size, a);
  return true;
}

void AArch64DirectCodeGen::lea(Reg dst, const Mem &a) {
  if (a.reloc != Reloc::None)
    return e.symbolAddress(dst, a.symbol, a.disp);
  uses_frame |= a.base == X29;
  if (a.index == NoReg)
    return addImm(dst, a.base, a.disp);
  e.shifted(ADD, true, dst, a.base, a.index, std::countr_zero(a.scale));
  if (a.disp)
    e.instImm(ADD, true, dst, dst, a.disp);
}

//===----------------------------------------------------------------------===//
// Branches and calls
//===----------------------------------------------------------------------===//

uint32_t AArch64DirectCodeGen::jump(BlockId b) {
  const uint32_t i = addBranch(b, /*is_conditional=*/false);
  e.word(B);
  valueEvent(ValueEvent::End);
  return i;
}

uint32_t AArch64DirectCodeGen::jumpOn(uint8_t cc, BlockId b) {
  if (has_far_branches)
    e.word(Bcond | 2 << 5 | (cc ^ 1));
  const uint32_t i = addBranch(b, /*is_conditional=*/!has_far_branches);
  e.word(has_far_branches ? B : Bcond | cc);
  return i;
}

void AArch64DirectCodeGen::call(Reg callee, uint32_t symbol, bool) {
  if (callee != NoReg)
    e.word(0xd63f0000 | callee << 5);
  else
    e.branch(/*is_call=*/true, symbol);
}

//===----------------------------------------------------------------------===//
// Frame
//===----------------------------------------------------------------------===//

// finish() removes what the function does not need: all of it, or parts of the
// size of the frame.
void AArch64DirectCodeGen::prologue() {
  frame_accesses.clear();
  returns.clear();
  uses_frame = false;
  e.pair(0xa9800000, X29, X30, SP, -16);
  event(CodeEvent::DefCfaOffset, 16);
  event(CodeEvent::Offset, -8, X30);
  event(CodeEvent::Offset, -16, X29);
  e.word(0x91000000 | SP << 5 | X29);
  event(CodeEvent::DefCfaRegister, 0, X29);
  e.word(0xd1400000 | SP << 5 | SP);
  e.word(0xd1000000 | SP << 5 | SP);
}

// The registers of what it returns or passes are locked.
void AArch64DirectCodeGen::epilogue(Reg callee, bool) {
  returns.push(offset());
  e.word(0x91000000 | X29 << 5 | SP);
  e.pair(0xa8c00000, X29, X30, SP, 16);
  event(CodeEvent::DefCfa, 0, SP);
  e.word(callee == NoReg ? RET : 0xd61f0000 | callee << 5);
  if (next_block != BlockId::None)
    event(CodeEvent::DefCfa, 16, X29);
}

void AArch64DirectCodeGen::finish() {
  const uint32_t area = alignTo(max_call_frame, stack_align), total = alignTo(frame_size + area, 16);
  if (total >= 1 << 24)
    return fail("frame size");
  for (auto [pos, disp, log2_size] : frame_accesses) {
    const uint32_t scaled = (total + disp) >> log2_size;
    if (scaled >= 4096)
      return has_far_frame = true, fail("far frame");
    e.setWord(pos, e.getWord(pos) | scaled << 10);
  }
  for (uint32_t pos : alloca_sums) {
    e.setWord(pos, e.getWord(pos) | area >> 12 << 10);
    e.setWord(pos + 4, e.getWord(pos + 4) | (area & 0xfff) << 10);
  }
  e.setWord(8, e.getWord(8) | total >> 12 << 10);
  e.setWord(12, e.getWord(12) | (total & 0xfff) << 10);

  // The offsets of the instructions to remove.
  OwnedVec<uint32_t> dropped;
  const bool needs_frame = total || has_dynamic_stack || has_calls || uses_frame;
  if (!needs_frame)
    dropped.push(0), dropped.push(4);
  if (total < 4096)
    dropped.push(8);
  if (!(total & 0xfff))
    dropped.push(12);
  for (uint32_t pos : returns) {
    if (!total && !has_dynamic_stack)
      dropped.push(pos);
    if (!needs_frame)
      dropped.push(pos + 4);
  }
  auto new_offset = [&](uint32_t offset) -> uint32_t {
    return offset - 4 * (std::lower_bound(dropped.begin(), dropped.end(), offset) - dropped.begin());
  };
  for (const Branch &b : branches) {
    const uint32_t target = b.block != BlockId::None ? block_offsets[b.block] : b.target;
    const int32_t distance = int32_t(new_offset(target) - new_offset(b.pos)) / 4;
    if (b.is_conditional && (distance < -(1 << 18) || distance >= 1 << 18))
      return has_far_branches = true, fail("far branch");
    e.setWord(b.pos, e.getWord(b.pos) |
                         (b.is_conditional ? (uint32_t(distance) & 0x7ffff) << 5 : uint32_t(distance) & 0x3ffffff));
  }
  // Without a frame, the tables for unwinding only have the function.
  if (!needs_frame) {
    uint32_t kept = 0;
    for (const CodeEvent &x : *events)
      if (x.kind < CodeEvent::DefCfa || x.kind > CodeEvent::Offset)
        (*events)[kept++] = x;
    events->shrink(kept);
  }
  for (CodeEvent &x : *events)
    x.offset = new_offset(x.offset);
  for (ValueEvent &x : history.events)
    x.offset = new_offset(x.offset);
  for (Fixup &x : e.fixups)
    x.offset = new_offset(x.offset);
  uint8_t *dst = e.code.begin();
  uint32_t src = 0;
  for (uint32_t pos : dropped) {
    dst = std::copy(e.code.begin() + src, e.code.begin() + pos, dst);
    src = pos + 4;
  }
  dst = std::copy(e.code.begin() + src, e.code.end(), dst);
  e.code.shrink(dst - e.code.begin());
}

std::string AArch64DirectCodeGen::compile(const Func &f, uint32_t i, FunctionCode &out) {
  has_far_frame = has_far_branches = false;
  for (;;) {
    const bool had_far_frame = has_far_frame, had_far_branches = has_far_branches;
    std::string reason = DirectCodeGen::compile(f, i, out);
    if (reason.empty() || (had_far_frame == has_far_frame && had_far_branches == has_far_branches))
      return reason;
  }
}
} // namespace lamvil
