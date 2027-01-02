//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Setting EFLAGS again where the scheduler finds them overwritten between an
// instruction and a reader of its flags, or read in another block.
//
// * recomputeX86Flags() offers something cheaper than a copy of the producer:
//   for a `sub` the `cmp` of the same operands, for an instruction whose flags
//   describe its result the `test` of that result, for an `add` whose carry
//   alone is read the `cmp` of the sum with its first operand.
// * prepareX86FlagRematerialization() makes a producer repeatable that reads
//   memory: a load and the register form, with a store behind where it wrote
//   memory. A producer that cannot be repeated at all, a locked instruction or
//   the last `sbb` of a wide subtraction, keeps the one condition its readers
//   test in a byte with a SETcc, and a comparison of that byte sets the flags
//   again.
//
//===----------------------------------------------------------------------===//

#include "Target/X86/X86.h"

namespace lamvil::mir {
namespace {
// A memory form as a load of its exact width and a register form, with the
// store of the result where the memory form wrote it.
struct Unfolded {
  MOpcode load = MOpcode::NONE, reg = MOpcode::NONE, store = MOpcode::NONE;
  // The memory operand is the left operand of the register form.
  bool memory_left = true;
};
} // namespace

// A comparison or bit test of memory, or arithmetic or logic with an operand in
// memory.
static Unfolded unfoldRead(MOpcode opcode, bool &arithmetic) {
  arithmetic = false;
#define X86_COMPARE(Bits, Load, Imm)                                                                                   \
  case MOpcode::CMP##Bits##rm:                                                                                         \
    return {MOpcode::Load, MOpcode::CMP##Bits##rr, MOpcode::NONE, false};                                              \
  case MOpcode::CMP##Bits##mr:                                                                                         \
    return {MOpcode::Load, MOpcode::CMP##Bits##rr, MOpcode::NONE, true};                                               \
  case MOpcode::CMP##Bits##mi##Imm:                                                                                    \
    return {MOpcode::Load, MOpcode::CMP##Bits##ri##Imm, MOpcode::NONE, true};                                          \
  case MOpcode::TEST##Bits##mr:                                                                                        \
    return {MOpcode::Load, MOpcode::TEST##Bits##rr, MOpcode::NONE, true};                                              \
  case MOpcode::TEST##Bits##mi##Imm:                                                                                   \
    return {MOpcode::Load, MOpcode::TEST##Bits##ri##Imm, MOpcode::NONE, true};
  switch (opcode) {
    X86_COMPARE(8, MOVZX32rm8, )
    X86_COMPARE(16, MOVZX32rm16, )
    X86_COMPARE(32, MOV32rm, )
    X86_COMPARE(64, MOV64rm, 32)
  case MOpcode::UCOMISSrm:
    return {MOpcode::MOVSSrm_alt, MOpcode::UCOMISSrr, MOpcode::NONE, false};
  case MOpcode::UCOMISDrm:
    return {MOpcode::MOVSDrm_alt, MOpcode::UCOMISDrr, MOpcode::NONE, false};
  default:
    break;
  }
#undef X86_COMPARE
  arithmetic = true;
#define X86_ARITHMETIC(Name)                                                                                           \
  case MOpcode::Name##8rm:                                                                                             \
    return {MOpcode::MOVZX32rm8, MOpcode::Name##8rr, MOpcode::NONE, false};                                            \
  case MOpcode::Name##16rm:                                                                                            \
    return {MOpcode::MOVZX32rm16, MOpcode::Name##16rr, MOpcode::NONE, false};                                          \
  case MOpcode::Name##32rm:                                                                                            \
    return {MOpcode::MOV32rm, MOpcode::Name##32rr, MOpcode::NONE, false};                                              \
  case MOpcode::Name##64rm:                                                                                            \
    return {MOpcode::MOV64rm, MOpcode::Name##64rr, MOpcode::NONE, false};
  switch (opcode) {
    X86_ARITHMETIC(ADD)
    X86_ARITHMETIC(SUB)
    X86_ARITHMETIC(AND)
    X86_ARITHMETIC(OR)
    X86_ARITHMETIC(XOR)
  default:
    return {};
  }
#undef X86_ARITHMETIC
}

// An instruction that updates memory. A narrow load zero-extends its
// register, but the computation and the store keep the width of the memory
// form, so the flags stay exact.
static Unfolded unfoldReadModifyWrite(MOpcode opcode) {
#define X86_UPDATE(Name)                                                                                               \
  case MOpcode::Name##8mi:                                                                                             \
    return {MOpcode::MOVZX32rm8, MOpcode::Name##8ri, MOpcode::MOV8mr};                                                 \
  case MOpcode::Name##8mr:                                                                                             \
    return {MOpcode::MOVZX32rm8, MOpcode::Name##8rr, MOpcode::MOV8mr};                                                 \
  case MOpcode::Name##16mi:                                                                                            \
    return {MOpcode::MOVZX32rm16, MOpcode::Name##16ri, MOpcode::MOV16mr};                                              \
  case MOpcode::Name##16mr:                                                                                            \
    return {MOpcode::MOVZX32rm16, MOpcode::Name##16rr, MOpcode::MOV16mr};                                              \
  case MOpcode::Name##32mi:                                                                                            \
    return {MOpcode::MOV32rm, MOpcode::Name##32ri, MOpcode::MOV32mr};                                                  \
  case MOpcode::Name##32mr:                                                                                            \
    return {MOpcode::MOV32rm, MOpcode::Name##32rr, MOpcode::MOV32mr};                                                  \
  case MOpcode::Name##64mi32:                                                                                          \
    return {MOpcode::MOV64rm, MOpcode::Name##64ri32, MOpcode::MOV64mr};                                                \
  case MOpcode::Name##64mr:                                                                                            \
    return {MOpcode::MOV64rm, MOpcode::Name##64rr, MOpcode::MOV64mr};
  switch (opcode) {
    X86_UPDATE(ADD)
    X86_UPDATE(SUB)
    X86_UPDATE(AND)
    X86_UPDATE(OR)
    X86_UPDATE(XOR)
  default:
    return {};
  }
#undef X86_UPDATE
}

// Whether the flags of op describe its result the way `test r, r` would: all
// of them, as after `and`, `or` and `xor`, or just ZF and SF; and the width.
// An immediate shift sets them only where its masked count is not zero.
static bool flagProducerKind(const Operation &op, bool &logic, unsigned &Width) {
  logic = false;
#define X86_BOTH(Name)                                                                                                 \
  case MOpcode::Name##32rr:                                                                                            \
  case MOpcode::Name##32rm:                                                                                            \
    Width = 32;                                                                                                        \
    return true;                                                                                                       \
  case MOpcode::Name##64rr:                                                                                            \
  case MOpcode::Name##64rm:                                                                                            \
    Width = 64;                                                                                                        \
    return true;
#define X86_WITH_IMMEDIATE(Name)                                                                                       \
  X86_BOTH(Name)                                                                                                       \
  case MOpcode::Name##32ri:                                                                                            \
    Width = 32;                                                                                                        \
    return true;                                                                                                       \
  case MOpcode::Name##64ri32:                                                                                          \
    Width = 64;                                                                                                        \
    return true;
  switch (op.name->opcode) {
    X86_WITH_IMMEDIATE(ADD)
    X86_WITH_IMMEDIATE(SUB)
  case MOpcode::NEG32r:
  case MOpcode::INC32r:
  case MOpcode::DEC32r:
  // After `sbb $0` ZF and SF can be had from the difference; CF and OF not.
  case MOpcode::SBB32ri:
    Width = 32;
    return true;
  case MOpcode::NEG64r:
  case MOpcode::INC64r:
  case MOpcode::DEC64r:
  case MOpcode::SBB64ri32:
    Width = 64;
    return true;
  case MOpcode::SHL32ri:
  case MOpcode::SHR32ri:
  case MOpcode::SAR32ri:
    Width = 32;
    return op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer & 31;
  case MOpcode::SHL64ri:
  case MOpcode::SHR64ri:
  case MOpcode::SAR64ri:
    Width = 64;
    return op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer & 63;
  default:
    break;
  }
  logic = true;
  switch (op.name->opcode) {
  // The byte forms are those of boolean logic.
  case MOpcode::AND8rr:
  case MOpcode::AND8ri:
  case MOpcode::OR8rr:
  case MOpcode::OR8ri:
  case MOpcode::XOR8rr:
  case MOpcode::XOR8ri:
    Width = 8;
    return true;
    X86_WITH_IMMEDIATE(AND)
    X86_WITH_IMMEDIATE(OR)
    X86_WITH_IMMEDIATE(XOR)
  default:
    return false;
  }
#undef X86_BOTH
#undef X86_WITH_IMMEDIATE
}

static const Property &immediateOf(const Operation &op) {
  return op.props[op.name->findSpec(OperandSpec::Immediate)->field];
}

// Readers of the carry flag alone.
static bool readsCarry(const Operation &op) {
  // The forms of ADC and SBB.
  return unsigned(op.name->opcode) - unsigned(MOpcode::ADC8rr) < 40;
}

// The register result that the flags of a producer describe.
static Value &producedValue(const Operation &op) {
  for (const OperandSpec &spec : op.name->specs)
    if (spec.kind == OperandSpec::WriteRegister && spec.mc_operand >= 0)
      return *op.results[spec.index];
  unreachable("a flag producer without a register result");
}

// A detached comparison of opcode with sources, and immediate if it takes one.
static Operation &makeComparison(MIFunction &f, MOpcode opcode, ArrayRef<Value *> sources,
                                 const Property *immediate = nullptr) {
  Operation &fresh = buildOperation(f, opcode, sources);
  if (immediate)
    fresh.props[fresh.name->findSpec(OperandSpec::Immediate)->field] = *immediate;
  return fresh;
}

// `cmp sum, a` for `sum = add a, b` whose flags are read for their carry
// alone: the sum is below `a` exactly when the addition carried. The memory
// operand of `add a, (p)` is not read again.
static Operation *carryOfSum(Operation &op) {
  MOpcode compare;
  bool has_immediate = false;
  switch (op.name->opcode) {
  case MOpcode::ADD64rr:
  case MOpcode::ADD64rm:
    compare = MOpcode::CMP64rr;
    break;
  case MOpcode::ADD64ri32:
    compare = MOpcode::CMP64ri32;
    has_immediate = true;
    break;
  case MOpcode::ADD32rr:
  case MOpcode::ADD32rm:
    compare = MOpcode::CMP32rr;
    break;
  case MOpcode::ADD32ri:
    compare = MOpcode::CMP32ri;
    has_immediate = true;
    break;
  default:
    return nullptr;
  }
  for (Operand &use : op.results.back()->uses()) {
    Operation *reader = use.getOperation();
    if (!reader)
      return nullptr;
    if (readsCarry(*reader))
      continue;
    unsigned *cc = getTestedCondition(*reader);
    if (!cc || (*cc != X86Cond::Below && *cc != X86Cond::AboveEqual))
      return nullptr;
  }
  Value &sum = producedValue(op);
  if (has_immediate)
    return &makeComparison(op.getFunction(), compare, {&sum}, &immediateOf(op));
  const OperandSpec *first = nullptr;
  for (const OperandSpec &spec : op.name->specs)
    if (spec.kind == OperandSpec::ReadRegister && spec.mc_operand >= 0 &&
        (!first || spec.mc_operand < first->mc_operand))
      first = &spec;
  return &makeComparison(op.getFunction(), compare, {&sum, op.operands[first->index]->get()});
}

// `cmp expected, old` for `lock cmpxchg`, which compares RAX, the expected
// value, with memory and leaves what memory held in RAX either way: every
// flag is that of the comparison.
static Operation *comparisonOfExchange(Operation &op) {
  MOpcode compare;
  switch (op.name->opcode) {
  case MOpcode::LCMPXCHG8:
    compare = MOpcode::CMP8rr;
    break;
  case MOpcode::LCMPXCHG16:
    compare = MOpcode::CMP16rr;
    break;
  case MOpcode::LCMPXCHG32:
    compare = MOpcode::CMP32rr;
    break;
  case MOpcode::LCMPXCHG64:
    compare = MOpcode::CMP64rr;
    break;
  default:
    return nullptr;
  }
  Value *expected = nullptr, *old = nullptr;
  for (Operand *o : op.operands)
    if (o->c.kind == Constraint::FixedReg)
      expected = o->get();
  for (Value *r : op.results)
    if (r->type.kind == Constraint::FixedReg && r->type.reg == X86::RAX)
      old = r;
  if (!expected || !old)
    return nullptr;
  return &makeComparison(op.getFunction(), compare, {expected, old});
}

// Whether the readers of flags look at ZF or SF alone. Arithmetic leaves the
// carry and the overflow of the operation.
static bool readsZeroOrSign(const Value &flags) {
  return all_of(flags.uses(), [](Operand &use) {
    unsigned *cc = use.getOperation() ? getTestedCondition(*use.getOperation()) : nullptr;
    return cc && (*cc == X86Cond::Equal || *cc == X86Cond::NotEqual || *cc == X86Cond::Sign || *cc == X86Cond::NotSign);
  });
}

// `test result, result` for an instruction whose flags describe its result,
// as far as their readers look at them.
static Operation *testOfResult(Operation &op) {
  bool logic;
  unsigned width;
  if (!flagProducerKind(op, logic, width))
    return nullptr;
  if (!logic && !readsZeroOrSign(*op.results.back()))
    return nullptr;
  MOpcode test = width == 8 ? MOpcode::TEST8rr : width == 32 ? MOpcode::TEST32rr : MOpcode::TEST64rr;
  Value &result = producedValue(op);
  return &makeComparison(op.getFunction(), test, {&result, &result});
}

namespace {
// How to set the flags a condition reads again from the result `v` of its
// SETcc, 0 or 1, so that the condition holds exactly where `v` is 1: with
// `test v, v`, or with opcode and immediate.
struct Restore {
  unsigned condition;
  MOpcode opcode;
  bool has_immediate;
  int64_t immediate;
};
} // namespace

// From the byte.
const Restore byte_restores[] = {
    // ZF = v, ZF = !v.
    {X86Cond::Equal, MOpcode::CMP8ri, true, 1},
    {X86Cond::NotEqual, MOpcode::TEST8rr, false, 0},
    // CF = !v.
    {X86Cond::AboveEqual, MOpcode::CMP8ri, true, 1},
    // SF = v: 1 + 127 is negative, 0 + 127 is not; SF = !v: 0 - 1 is.
    {X86Cond::Sign, MOpcode::CMP8ri, true, -127},
    {X86Cond::NotSign, MOpcode::CMP8ri, true, 1},
    // OF = v: 1 + 127 overflows, 0 + 127 does not.
    {X86Cond::Overflow, MOpcode::CMP8ri, true, -127},
    // CF = 0, ZF = !v.
    {X86Cond::Above, MOpcode::TEST8rr, false, 0},
    // SF = OF = 0, ZF = !v.
    {X86Cond::Greater, MOpcode::TEST8rr, false, 0},
    // 1 - 1 is zero, 0 - 1 negative without overflow: SF != OF = !v.
    {X86Cond::GreaterEqual, MOpcode::CMP8ri, true, 1},
    // One set bit is odd parity: PF = !v.
    {X86Cond::NotParity, MOpcode::TEST8rr, false, 0},
};

// From the byte zero-extended to 32 bits, as the result of a SETcc often is.
const Restore word_restores[] = {
    // CF = v, CF = !v.
    {X86Cond::Below, MOpcode::BT32ri8, true, 0},
    {X86Cond::AboveEqual, MOpcode::CMP32ri, true, 1},
    {X86Cond::Equal, MOpcode::CMP32ri, true, 1},
    {X86Cond::NotEqual, MOpcode::TEST32rr, false, 0},
    // SF = v: 1 + (2^31 - 1) is negative, 0 + (2^31 - 1) is not.
    {X86Cond::Sign, MOpcode::CMP32ri, true, -((int64_t(1) << 31) - 1)},
    {X86Cond::NotSign, MOpcode::CMP32ri, true, 1},
};

static const Restore *findRestore(ArrayRef<Restore> restores, unsigned condition) {
  for (const Restore &r : restores)
    if (r.condition == condition)
      return &r;
  return nullptr;
}

static Operation &makeRestore(MIFunction &f, const Restore &r, Value &v) {
  if (!r.has_immediate)
    return makeComparison(f, r.opcode, {&v, &v});
  Property immediate;
  immediate.integer = r.immediate;
  return makeComparison(f, r.opcode, {&v}, &immediate);
}

// The condition pair that all readers of flags test, by its even member: one
// condition or its negation, the carry of ADC and SBB being "below". -1 where
// they read other flags too, or read them otherwise.
static int conditionPair(const Value &flags) {
  int pair = -1;
  for (Operand &use : flags.uses()) {
    Operation *reader = use.getOperation();
    if (!reader)
      return -1;
    unsigned condition = X86Cond::Below;
    if (!readsCarry(*reader)) {
      unsigned *cc = getTestedCondition(*reader);
      if (!cc || *cc >= X86Cond::Float)
        return -1;
      condition = *cc & ~X86Cond::Negated;
    }
    if (pair >= 0 && pair != int(condition))
      return -1;
    pair = condition;
  }
  return pair;
}

// Whether op cannot be repeated to set its flags again: it stores, has other
// effects, or reads flags itself, which are gone where its own are.
static bool needsCapture(const Operation &op) {
  return op.hasTrait(Trait::MayStore | Trait::SideEffects) ||
         any_of(op.operands, [](const Operand *o) { return o->get() && o->get()->type.assignedReg() == X86::EFLAGS; });
}

// For an instruction that cannot be repeated whose flags are read for one
// condition or its negation alone, by a SETcc among others: an instruction
// that sets those flags from the result of the SETcc again.
static Operation *flagOfSetcc(Operation &op) {
  if (!needsCapture(op))
    return nullptr;
  Value &flags = *op.results.back();
  if (conditionPair(flags) < 0)
    return nullptr;
  MIFunction &f = op.getFunction();
  for (Operand &use : flags.uses()) {
    Operation *reader = use.getOperation();
    if (!reader || reader->name->opcode != MOpcode::SETCCr)
      continue;
    unsigned condition = *getTestedCondition(*reader);
    Value &byte = *reader->results[0];
    if (const Restore *r = findRestore(word_restores, condition))
      for (Operand &byte_use : byte.uses())
        if (Operation *extension = byte_use.getOperation(); extension && extension->name->opcode == MOpcode::MOVZX32rr8)
          return &makeRestore(f, *r, *extension->results[0]);
    if (const Restore *r = findRestore(byte_restores, condition))
      return &makeRestore(f, *r, byte);
  }
  return nullptr;
}

// For `test` of a byte that a SETcc wrote, with itself or with 1: lets the readers test the condition of the SETcc.
static bool reuseCondition(Operation &test) {
  switch (test.name->opcode) {
  case MOpcode::TEST8ri:
  case MOpcode::TEST32ri:
    if (immediateOf(test).is_address || immediateOf(test).integer != 1)
      return false;
    break;
  case MOpcode::TEST8rr:
  case MOpcode::TEST32rr:
    if (test.operands[0]->get() != test.operands[1]->get())
      return false;
    break;
  default:
    return false;
  }
  Value *byte = test.operands[0]->get(), &tested = *test.results.back();
  if (const Operation *op = byte->getDefiningOperation(); op && op->name->opcode == MOpcode::MOVZX32rr8)
    byte = op->operands[0]->get();
  Operation *setcc = byte->getDefiningOperation();
  if (!setcc || setcc->parent != test.parent ||
      (setcc->name->opcode != MOpcode::SETCCr && setcc->name->opcode != MOpcode::SETCC32r))
    return false;
  const unsigned condition = *getTestedCondition(*setcc);
  Value &flags = *setcc->operands.back()->get();
  const Operation *producer = flags.getDefiningOperation();
  // Flags that cannot be computed again are kept in one byte, which has one condition.
  if (condition >= X86Cond::Float || !producer || producer->parent != test.parent ||
      (needsCapture(*producer) && conditionPair(flags) < 0) || conditionPair(tested) != int(X86Cond::Equal))
    return false;
  for (Operand &use : tested.uses()) {
    unsigned &cc = *getTestedCondition(*use.getOperation());
    cc = cc == X86Cond::NotEqual ? condition : condition ^ X86Cond::Negated;
  }
  tested.replaceAllUsesWith(flags);
  return true;
}

void reuseX86Flags(MIFunction &f) {
  for (Block *b : f.blocks)
    for (unsigned i = b->operations.size(); i--;) {
      Operation &test = *b->operations[i];
      MOpcode opcode = test.name->opcode;
      if (reuseCondition(test)) {
        removeOperation(test);
        continue;
      }
      unsigned tested = opcode == MOpcode::TEST8rr ? 8 : opcode == MOpcode::TEST32rr ? 32 : 64, width;
      if ((tested == 64 && opcode != MOpcode::TEST64rr) || test.operands[0]->get() != test.operands[1]->get())
        continue;
      Value &v = *test.operands[0]->get(), &flags = *test.results.back();
      // The overflow flag is 0 behind it, but not behind the instruction that computes `v`.
      for (Operand &use : flags.uses())
        if (unsigned *cc = use.getOperation() ? getTestedCondition(*use.getOperation()) : nullptr)
          *cc = *cc == X86Cond::Less ? X86Cond::Sign : *cc == X86Cond::GreaterEqual ? X86Cond::NotSign : *cc;
      Operation *op = v.getDefiningOperation();
      bool logic;
      if (!op || op->parent != b || !flagProducerKind(*op, logic, width) || width != tested ||
          &producedValue(*op) != &v)
        continue;
      if (!logic && (!readsZeroOrSign(flags) || !readsZeroOrSign(*op->results.back())))
        continue;
      flags.replaceAllUsesWith(*op->results.back());
      removeOperation(test);
    }
}

Operation *recomputeX86Flags(Operation &op, Operation &before) {
  Operation *fresh;
  MOpcode compare = MOpcode::NONE;
  switch (op.name->opcode) {
  case MOpcode::SUB32rr:
    compare = MOpcode::CMP32rr;
    break;
  case MOpcode::SUB32ri:
    compare = MOpcode::CMP32ri;
    break;
  case MOpcode::SUB64rr:
    compare = MOpcode::CMP64rr;
    break;
  case MOpcode::SUB64ri32:
    compare = MOpcode::CMP64ri32;
    break;
  default:
    break;
  }
  if (compare != MOpcode::NONE) {
    // The comparison that sets the same flags without the difference.
    SmallVector<Value *, 2> sources;
    for (Operand *o : op.operands)
      sources.push_back(o->get());
    fresh = &makeComparison(op.getFunction(), compare, sources, sources.size() == 1 ? &immediateOf(op) : nullptr);
  } else {
    fresh = carryOfSum(op);
    if (!fresh)
      fresh = comparisonOfExchange(op);
    if (!fresh)
      fresh = testOfResult(op);
    if (!fresh)
      fresh = flagOfSetcc(op);
    if (!fresh)
      return nullptr;
  }
  insertBefore(before, *fresh);
  return fresh;
}

// Keep the flags of op, which cannot be repeated, in a byte: a SETcc right
// behind it of the one condition pair its readers test, and a comparison of
// that byte which sets those flags again and which all readers read instead.
// That comparison can be repeated wherever the flags are overwritten.
static Value *captureFlags(Operation &op, Value &flags) {
  if (op.hasTrait(Trait::Terminator) || !needsCapture(op) || &flags != op.results.back())
    return nullptr;
  int pair = conditionPair(flags);
  if (pair < 0)
    return nullptr;
  // The member of each pair that a byte restores.
  unsigned capture = pair == X86Cond::Overflow || pair == X86Cond::Sign ? pair : pair | X86Cond::Negated;
  MIFunction &f = op.getFunction();
  Block &b = *op.parent;
  Operation &following = *b.operations[find(b.operations, &op) - b.operations.begin() + 1];
  // The readers move to the restored flags before the SETcc reads the old.
  Operation &setcc = buildOperation(f, MOpcode::SETCCr, {nullptr});
  *getTestedCondition(setcc) = capture;
  Operation &test = makeRestore(f, *findRestore(byte_restores, capture), *setcc.results[0]);
  Value &restored = *test.results.back();
  flags.replaceAllUsesWith(restored);
  setcc.operands[0]->set(&flags);
  insertBefore(following, setcc);
  insertBefore(following, test);
  return &restored;
}

Value *prepareX86FlagRematerialization(Value &flags) {
  Operation &op = *flags.getDefiningOperation();
  MIFunction &f = op.getFunction();
  const OperationName &name = *op.name;
  auto address_of = [&](Value *&base, Value *&index) -> const AddressMode & {
    const AddressMode &mode = op.props[name.findSpec(OperandSpec::Address)->field].address;
    base = mode.base >= 0 ? op.operands[mode.base]->get() : nullptr;
    index = mode.index >= 0 ? op.operands[mode.index]->get() : nullptr;
    return mode;
  };
  auto state_of = [&] { return op.operands[name.findSpec(OperandSpec::ReadState)->index]->get(); };
  // The register that the memory form reads besides the address.
  auto other_source = [&]() -> Value * {
    for (const OperandSpec &spec : name.specs)
      if (spec.kind == OperandSpec::ReadRegister && spec.mc_operand >= 0)
        return op.operands[spec.index]->get();
    return nullptr;
  };
  auto set_immediate = [&](Operation &fresh) {
    if (const OperandSpec *spec = fresh.name->findSpec(OperandSpec::Immediate))
      fresh.props[spec->field] = immediateOf(op);
  };

  if (Unfolded form = unfoldReadModifyWrite(name.opcode); form.load != MOpcode::NONE) {
    if (op.results.size() != 2 || &flags != op.results[1])
      return nullptr;
    Value *base, *index;
    const AddressMode &mode = address_of(base, index);
    Operation &load = buildOperation(f, form.load, {}, state_of(), &mode, base, index);
    Value &loaded = *load.results[1];
    SmallVector<Value *, 2> sources = {&loaded};
    if (Value *other = other_source())
      sources.push_back(other);
    Operation &compute = buildOperation(f, form.reg, sources);
    set_immediate(compute);
    Operation &store = buildOperation(f, form.store, {compute.results[0]}, load.results[0], &mode, base, index);
    insertBefore(op, load);
    insertBefore(op, compute);
    insertBefore(op, store);
    load.loc = compute.loc = op.loc;
    takePlace(store, op);
    op.results[0]->replaceAllUsesWith(*store.results[0]);
    flags.replaceAllUsesWith(*compute.results.back());
    removeOperation(op);
    return compute.results.back();
  }

  bool arithmetic;
  Unfolded form = unfoldRead(name.opcode, arithmetic);
  if (form.load == MOpcode::NONE)
    return captureFlags(op, flags);
  if (op.results.size() != (arithmetic ? 3u : 2u) || &flags != op.results.back())
    return nullptr;
  Value *base, *index;
  const AddressMode &mode = address_of(base, index);
  Operation &load = buildOperation(f, form.load, {}, state_of(), &mode, base, index);
  Value &loaded = *load.results[1];
  SmallVector<Value *, 2> sources = {&loaded};
  if (Value *other = other_source())
    sources.insert(form.memory_left ? sources.end() : sources.begin(), other);
  Operation &compare = buildOperation(f, form.reg, sources);
  set_immediate(compare);
  if (arithmetic)
    op.results[1]->replaceAllUsesWith(*compare.results[0]);
  if (arithmetic)
    f.addTwin(*op.results[1], *compare.results[0]);
  load.loc = compare.loc = op.loc;
  insertBefore(op, load);
  insertBefore(op, compare);
  op.results[0]->replaceAllUsesWith(*load.results[0]);
  flags.replaceAllUsesWith(*compare.results.back());
  removeOperation(op);
  return compare.results.back();
}
} // namespace lamvil::mir
