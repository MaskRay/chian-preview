//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Code placement for x86, and its policy for common subexpressions.
//
// `cmp a, b` sets the flags `sub a, b` does, so a comparison next to a
// subtraction of the same operands and width need not be computed: its flag
// readers read the flags of the subtraction. Operands in the opposite order
// are fine as long as every flag reader tests a condition that has a
// counterpart for swapped operands, which it then gets: `a < b` becomes
// `b > a`. An instruction that computes the same with its two operands
// swapped is equal to one that has them the other way round.
//
//===----------------------------------------------------------------------===//

#include "Machine/Passes.h"
#include "Target/X86/X86.h"

namespace lamvil::mir {
// The subtraction whose flags opcode sets, a subtraction or a comparison in
// register or immediate form; NONE for any other.
static MOpcode subtractionOf(MOpcode opcode) {
  switch (opcode) {
  case MOpcode::SUB32rr:
  case MOpcode::CMP32rr:
    return MOpcode::SUB32rr;
  case MOpcode::SUB32ri:
  case MOpcode::CMP32ri:
    return MOpcode::SUB32ri;
  case MOpcode::SUB64rr:
  case MOpcode::CMP64rr:
    return MOpcode::SUB64rr;
  case MOpcode::SUB64ri32:
  case MOpcode::CMP64ri32:
    return MOpcode::SUB64ri32;
  default:
    return MOpcode::NONE;
  }
}

// Whether the instruction computes the same with its two register sources
// swapped and nothing else changed. Of two NaN operands floating-point
// addition and multiplication return the first, which LLVM leaves
// unspecified; minimum and maximum are not among these, as of a NaN or two
// zeros they return the second.
static bool isCommutative(MOpcode opcode) {
#define INTEGER(Name)                                                                                                  \
  case MOpcode::Name##8rr:                                                                                             \
  case MOpcode::Name##16rr:                                                                                            \
  case MOpcode::Name##32rr:                                                                                            \
  case MOpcode::Name##64rr:
  switch (opcode) {
    INTEGER(ADD)
    INTEGER(AND)
    INTEGER(OR)
    INTEGER(XOR)
    INTEGER(TEST)
  case MOpcode::IMUL32rr:
  case MOpcode::IMUL64rr:
  case MOpcode::ADDSSrr:
  case MOpcode::ADDSDrr:
  case MOpcode::MULSSrr:
  case MOpcode::MULSDrr:
  case MOpcode::ANDPSrr:
  case MOpcode::ORPSrr:
  case MOpcode::XORPSrr:
  case MOpcode::PADDBrr:
  case MOpcode::PADDWrr:
  case MOpcode::PADDDrr:
  case MOpcode::PADDQrr:
  case MOpcode::PCMPEQBrr:
  case MOpcode::PCMPEQWrr:
  case MOpcode::PCMPEQDrr:
  case MOpcode::PMULLWrr:
  case MOpcode::PMULHWrr:
  case MOpcode::PMULHUWrr:
  case MOpcode::PMULUDQrr:
  case MOpcode::PMINSWrr:
  case MOpcode::PMAXSWrr:
  case MOpcode::PMINUBrr:
  case MOpcode::PMAXUBrr:
  case MOpcode::PMAXUWrr:
  case MOpcode::PMAXUDrr:
  case MOpcode::PMINUWrr:
  case MOpcode::PMINUDrr:
  case MOpcode::PMAXSBrr:
  case MOpcode::PMAXSDrr:
  case MOpcode::PMINSBrr:
  case MOpcode::PMINSDrr:
  case MOpcode::PMULLDrr:
  case MOpcode::PCMPEQQrr:
  case MOpcode::ADDPSrr:
  case MOpcode::ADDPDrr:
  case MOpcode::MULPSrr:
  case MOpcode::MULPDrr:
    return true;
    // The factors.
#define FUSED(Name)                                                                                                    \
  case MOpcode::Name##213SSr:                                                                                          \
  case MOpcode::Name##213SDr:                                                                                          \
  case MOpcode::Name##213PSr:                                                                                          \
  case MOpcode::Name##213PDr:                                                                                          \
  case MOpcode::Name##213SSm:                                                                                          \
  case MOpcode::Name##213SDm:                                                                                          \
  case MOpcode::Name##213PSm:                                                                                          \
  case MOpcode::Name##213PDm:
    FUSED(VFMADD)
    FUSED(VFMSUB)
    FUSED(VFNMADD)
    FUSED(VFNMSUB)
#undef FUSED
    return true;
#define INTRINSIC(Name, LLVMName)
#define X86_PACKED(Name, LLVMName, Commutes)                                                                           \
  case MOpcode::Name##rr:                                                                                              \
    return Commutes;
#define X86_REGISTERS(Name, LLVMName)
#define X86_VECTOR(Name, LLVMName, Inst, Opcode)
#define X86_SCALAR(Name, LLVMName, Opcode)
#define X86_TEST(Name, LLVMName, Condition)
#include "IR/Intrinsics.def"
  default:
    return false;
  }
#undef INTEGER
}

// The condition that holds for the flags of a comparison with its operands
// swapped, `a < b` for `b > a`; false if there is none, as for the sign flag
// alone. Unordered stays unordered. This is not the negation.
static bool swapCondition(unsigned &cc) {
  static const uint8_t pairs[][2] = {
      {0x2, 0x7}, {0x6, 0x3}, {0xC, 0xF}, {0xE, 0xD}, {0x12, 0x37}, {0x16, 0x33}, {0x32, 0x17}, {0x36, 0x13},
  };
  for (auto &[a, b] : pairs) {
    if (cc == a || cc == b) {
      cc = cc == a ? b : a;
      return true;
    }
  }
  switch (cc) {
  // Equality and orderedness.
  case 0x4:
  case 0x5:
  case 0x14:
  case 0x15:
  case 0x1A:
  case 0x1B:
  case 0x34:
  case 0x35:
    return true;
  default:
    return false;
  }
}

// Have every reader of flags test the condition for swapped operands, if all
// of them can: each has to test a condition that has such a counterpart, and
// only a branch can test one that needs the parity flag besides.
bool swapX86ConditionsOfReaders(Value &flags, bool apply) {
  constexpr unsigned needs_parity = 0x20;
  SmallVector<std::pair<unsigned *, unsigned>, 4> swapped;
  for (Operand &use : flags.uses()) {
    Operation *reader = use.getOperation();
    unsigned *cc = reader ? getTestedCondition(*reader) : nullptr;
    if (!cc)
      return false;
    unsigned fresh = *cc;
    if (!swapCondition(fresh) || (fresh & needs_parity && reader->name->opcode != MOpcode::JCC_1))
      return false;
    swapped.push_back({cc, fresh});
  }
  if (apply)
    for (auto [cc, fresh] : swapped)
      *cc = fresh;
  return true;
}

bool isX86TiedCommutative(const OperationName &name) { return isCommutative(name.opcode); }

void getX86Commutations(const Operation &op, SmallVectorImpl<std::pair<unsigned, unsigned>> &swaps) {
  unsigned sources[2], num_sources = 0;
  for (const OperandSpec &spec : op.name->specs)
    if (spec.kind == OperandSpec::ReadRegister && spec.mc_operand >= 0 && num_sources != 2)
      sources[num_sources++] = spec.index;
  switch (op.name->opcode) {
  case MOpcode::CMP8rr:
  case MOpcode::CMP16rr:
  case MOpcode::CMP32rr:
  case MOpcode::CMP64rr:
    // Only where every reader of the flags has a condition for swapped
    // operands.
    if (!swapX86ConditionsOfReaders(*op.results.back(), /*apply=*/false))
      return;
    break;
  // The condition is negated with the sources.
  case MOpcode::CMOV32rr:
  case MOpcode::CMOV64rr:
    break;
  default:
    if (!isX86TiedCommutative(*op.name))
      return;
  }
  swaps.push_back({sources[0], sources[1]});
}

bool isPlainX86Commutation(const Operation &op) { return isX86TiedCommutative(*op.name); }

void adjustX86Commutation(Operation &op) {
  if (isX86IntegerComparison(op.name->opcode)) {
    [[maybe_unused]] bool swapped = swapX86ConditionsOfReaders(*op.results.back());
    assert(swapped && "a reader of the flags without a swapped condition");
  } else if (unsigned *condition = getTestedCondition(op)) {
    *condition ^= X86Cond::Negated;
  }
}

namespace {
class X86CSE : public MoveCSE {
  enum KeyKind { Structural, Commutative, Subtraction };

  static bool getCommutativeKey(const Operation &op, CSEKey &key);

public:
  X86CSE() : MoveCSE(MOpcode::MOV32rr) {}
  bool getKey(const Operation &op, CSEKey &key) const override;
  Operation *merge(Operation &existing, Operation &fresh) override;
};
} // namespace

// The two swappable sources as a set, each with the part of its value that it
// reads but without the tie, which belongs to the position.
bool X86CSE::getCommutativeKey(const Operation &op, CSEKey &key) {
  if (!op.name->fields.empty() ||
      any_of(op.operands, [](const Operand *o) { return o->c.kind != Constraint::RegClass; }))
    return false;
  int sources[2];
  unsigned num_sources = 0;
  for (const OperandSpec &spec : op.name->specs)
    if (spec.kind == OperandSpec::ReadRegister && spec.mc_operand >= 0 && num_sources != 2)
      sources[num_sources++] = spec.index;
  assert(num_sources == 2);
  using Read = std::tuple<const Value *, unsigned, unsigned>;
  auto read_of = [&](unsigned i) {
    const Operand &o = *op.operands[i];
    return Read(o.get(), o.c.reg_class, o.c.sub_reg);
  };
  auto add = [&](const Read &r) {
    key.addPointer(std::get<0>(r));
    key.add(std::get<1>(r) | std::get<2>(r) << 16);
  };
  key.add(Commutative);
  key.addPointer(op.name);
  Read first = read_of(sources[0]), second = read_of(sources[1]);
  if (second < first)
    std::swap(first, second);
  add(first);
  add(second);
  key.add(op.operands.size());
  for (unsigned i = 0, e = op.operands.size(); i != e; ++i)
    if (int(i) != sources[0] && int(i) != sources[1])
      add(read_of(i));
  return true;
}

bool X86CSE::getKey(const Operation &op, CSEKey &key) const {
  MOpcode opcode = op.name->opcode;
  if (MOpcode sub = subtractionOf(opcode); sub != MOpcode::NONE) {
    // The two registers as a set, so that `cmp b, a` finds `sub a, b`.
    key.add(Subtraction);
    key.add(unsigned(sub));
    const Value *first = op.operands[0]->get();
    if (sub == MOpcode::SUB32rr || sub == MOpcode::SUB64rr) {
      const Value *second = op.operands[1]->get();
      if (std::less<const Value *>()(second, first))
        std::swap(first, second);
      key.addPointer(first);
      key.addPointer(second);
      return true;
    }
    key.addPointer(first);
    const OperandSpec *spec =
        find_if(op.name->specs, [](const OperandSpec &s) { return s.kind == OperandSpec::Immediate; });
    const Property &immediate = op.props[spec->field];
    key.add(immediate.integer);
    key.add(immediate.is_address);
    if (immediate.is_address) {
      const ConstantAddress &address = immediate.address.address;
      key.add(address.offset);
      key.add(unsigned(address.relocation) | unsigned(address.symbol_kind) << 8);
      key.add(address.symbol);
      key.addPointer(address.object);
      key.addPointer(address.table_block);
    }
    return true;
  }
  if (isCommutative(opcode) && getCommutativeKey(op, key)) {
    addResultClasses(op, key);
    return true;
  }
  key.add(Structural);
  return MoveCSE::getKey(op, key);
}

Operation *X86CSE::merge(Operation &existing, Operation &fresh) {
  if (subtractionOf(existing.name->opcode) == MOpcode::NONE)
    return MoveCSE::merge(existing, fresh);
  auto is_sub = [](const Operation &op) { return subtractionOf(op.name->opcode) == op.name->opcode; };
  // The key made sure of the same two values.
  bool swapped = existing.operands[0]->get() != fresh.operands[0]->get();
  if (is_sub(existing) && is_sub(fresh)) {
    // in the opposite order they compute different values.
    if (swapped)
      return nullptr;
    replaceOperation(fresh, existing);
    return &existing;
  }
  // The subtraction survives if there is one, which it may only from the same
  // block where it came second; the other operation only has flags.
  Operation *survivor = &existing, *dropped = &fresh;
  if (is_sub(fresh)) {
    if (fresh.parent != existing.parent)
      return nullptr;
    std::swap(survivor, dropped);
  }
  Value &flags = *dropped->results.back();
  if (swapped && !swapX86ConditionsOfReaders(flags))
    return nullptr;
  flags.replaceAllUsesWith(*survivor->results.back());
  removeOperation(*dropped);
  return survivor;
}

void X86Generator::place(MIFunction &f, const CFGInfo &cfg) const {
  X86CSE policy;
  // EFLAGS cannot be saved across a block boundary.
  placeOperations(f, cfg, getUnits(X86::EFLAGS), policy);
  removeUpperHalfClears(f, MOpcode::MOV32rr);
  // What placement left next to its only reader.
  foldConstantLoads(f, cfg.loops);
  reuseX86Flags(f);
}
} // namespace lamvil::mir
