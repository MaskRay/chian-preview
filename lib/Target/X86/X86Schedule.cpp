//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Instruction scheduling for x86: what the scheduler has to know of the
// registers, and the hooks that set EFLAGS again.
//
//===----------------------------------------------------------------------===//

#include "Machine/Passes.h"
#include "Target/X86/X86.h"

namespace lamvil::mir {
namespace {
enum class FusionKind { None, Test, Compare, Increment };
} // namespace

// What a conditional branch right behind the instruction fuses as: `test` and
// `and`, `cmp`, `add` and `sub`, or `inc` and `dec`, of registers, immediates
// and one memory operand.
static FusionKind fusionKind(MOpcode opcode) {
  auto in = [&](MOpcode first, unsigned count) { return unsigned(opcode) - unsigned(first) < count; };
  // The forms are rr, rm, ri, mr and mi, each of four sizes.
  if (in(MOpcode::CMP8rr, 16) || in(MOpcode::ADD8rr, 12) || in(MOpcode::SUB8rr, 12))
    return FusionKind::Compare;
  // Those of TEST are rr, ri, mr and mi.
  if (in(MOpcode::TEST8rr, 12) || in(MOpcode::AND8rr, 12))
    return FusionKind::Test;
  if (in(MOpcode::INC8r, 4) || in(MOpcode::DEC8r, 4))
    return FusionKind::Increment;
  return FusionKind::None;
}

// Whether the processor fuses first with the conditional branch second that
// reads its flags. Memory with an immediate and RIP-relative accesses do not
// fuse.
bool X86Generator::fuses(const Operation &first, const Operation &second) const {
  if (second.name->opcode != MOpcode::JCC_1)
    return false;
  if (none_of(second.operands, [&](const Operand *o) {
        const Value *v = o->get();
        return v->getDefiningOperation() == &first && v->type.kind == Constraint::FixedReg &&
               v->type.reg == X86::EFLAGS;
      }))
    return false;
  FusionKind kind = fusionKind(first.name->opcode);
  if (kind == FusionKind::None)
    return false;
  if (const OperandSpec *spec = first.name->findSpec(OperandSpec::Address)) {
    const AddressMode &mode = first.props[spec->field].address;
    if (mode.has_address && !mode.address.object && mode.address.symbol_kind != ConstantAddress::NoSymbol)
      return false;
  }
  if (kind == FusionKind::Test)
    return true;
  unsigned condition = *getTestedCondition(const_cast<Operation &>(second));
  switch (condition) {
  case X86Cond::Equal:
  case X86Cond::NotEqual:
  case X86Cond::Less:
  case X86Cond::LessEqual:
  case X86Cond::Greater:
  case X86Cond::GreaterEqual:
    return true;
  case X86Cond::Below:
  case X86Cond::BelowEqual:
  case X86Cond::Above:
  case X86Cond::AboveEqual:
    return kind == FusionKind::Compare;
  default:
    return false;
  }
}

bool X86Generator::hasSeparateResult(const Operation &op) const {
  switch (op.name->opcode) {
  case MOpcode::SHL32ri:
  case MOpcode::SHL64ri: {
    int64_t count = op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer;
    if (count < 1 || count > 3)
      return false;
    break;
  }
  case MOpcode::ADD32rr:
  case MOpcode::ADD64rr:
  case MOpcode::ADD32ri:
  case MOpcode::ADD64ri32:
  case MOpcode::SUB32ri:
  case MOpcode::SUB64ri32:
  case MOpcode::INC32r:
  case MOpcode::INC64r:
  case MOpcode::DEC32r:
  case MOpcode::DEC64r:
    break;
  default:
    return false;
  }
  return !op.results.back()->hasUses();
}
} // namespace lamvil::mir
