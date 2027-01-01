//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// What a register holds above the bits a value needs: where an instruction
// leaves those bits zero or copies of the sign bit of the value. A block
// argument has the facts that all its incoming values share.
//
// Register allocation asks for the block arguments of 32 bits whose register
// holds their sign beyond bit 31: something reads those whole, and a 32-bit
// copy, store or reload would clear the upper half.
//
//===----------------------------------------------------------------------===//

#include "Target/X86/X86.h"

namespace lamvil::mir {
namespace {
// Bits bits to width - 1 are zero, or with sign copies of bit bits - 1.
struct ExtensionFact {
  unsigned bits;
  bool sign;
  unsigned width = 64;

  bool operator==(const ExtensionFact &rhs) const { return bits == rhs.bits && sign == rhs.sign && width == rhs.width; }
};
using Extensions = SmallVector<ExtensionFact, 2>;

class KnownExtensions {
  DenseMap<const Value *, Extensions> cache;
  DenseSet<const Value *> pending;

  Extensions ofBlockArgument(const Value &argument);
  Extensions ofResult(const Value &result);
  std::optional<unsigned> zeroBits(const Value *v, unsigned width);
  std::optional<unsigned> leaZeroBits(const Operation &op, const AddressMode &mode, unsigned width);

public:
  Extensions facts(const Value &v);
};
} // namespace

// The strongest fact that both A and b imply.
static std::optional<ExtensionFact> meetOne(const ExtensionFact &a, const ExtensionFact &b) {
  unsigned width = std::min(a.width, b.width);
  unsigned bits;
  bool sign;
  if (a.sign == b.sign) {
    bits = std::max(a.bits, b.bits);
    sign = a.sign;
  } else {
    const ExtensionFact &zero = a.sign ? b : a;
    const ExtensionFact &is_signed = a.sign ? a : b;
    bits = std::max(zero.bits + 1, is_signed.bits);
    sign = true;
  }
  if (bits < width)
    return ExtensionFact{bits, sign, width};
  return std::nullopt;
}

// The facts of a value that is either A or b.
static Extensions meet(const Extensions &a, const Extensions &b) {
  Extensions result;
  for (const ExtensionFact &fact_a : a)
    for (const ExtensionFact &fact_b : b)
      if (std::optional<ExtensionFact> fact = meetOne(fact_a, fact_b))
        if (!is_contained(result, *fact))
          result.push_back(*fact);
  return result;
}

Extensions KnownExtensions::facts(const Value &v) {
  auto cached = cache.find(&v);
  if (cached != cache.end())
    return cached->second;
  // A cycle through block arguments: nothing is known.
  if (!pending.insert(&v).second)
    return {};
  Extensions result = v.getDefiningOperation() ? ofResult(v) : ofBlockArgument(v);
  pending.erase(&v);
  cache[&v] = result;
  return result;
}

Extensions KnownExtensions::ofBlockArgument(const Value &argument) {
  const Block &b = *cast<Block>(argument.owner);
  Extensions result;
  bool first = true;
  for (BlockEdge *edge : b.ins) {
    Value *incoming = edge->operands[argument.number]->get();
    if (!incoming)
      return {};
    Extensions known = facts(*incoming);
    result = first ? known : meet(result, known);
    first = false;
    if (result.empty())
      return {};
  }
  return result;
}

// The fewest bits v is zero-extended from within width, if any.
std::optional<unsigned> KnownExtensions::zeroBits(const Value *v, unsigned width) {
  if (!v || !v->getDefiningOperation())
    return std::nullopt;
  std::optional<unsigned> bits;
  for (const ExtensionFact &fact : facts(*v))
    if (!fact.sign && fact.width >= width && (!bits || fact.bits < *bits))
      bits = fact.bits;
  return bits;
}

static unsigned bitLength(uint64_t v) { return 64 - std::countl_zero(v); }

// Below how many bits the sum of a LEA lies, where its terms are known to be
// zero-extended and its displacement is a small number that is not negative:
// each term is below two to the bits of the widest, and each further term can
// carry one bit more.
std::optional<unsigned> KnownExtensions::leaZeroBits(const Operation &op, const AddressMode &mode, unsigned width) {
  if (mode.segment != Segment::None ||
      (mode.has_address && (mode.address.symbol_kind != ConstantAddress::NoSymbol || mode.address.offset < 0)))
    return std::nullopt;
  SmallVector<unsigned, 3> terms;
  if (mode.base >= 0) {
    std::optional<unsigned> bits = zeroBits(op.operands[mode.base]->get(), width);
    if (!bits)
      return std::nullopt;
    terms.push_back(*bits);
  }
  if (mode.index >= 0) {
    std::optional<unsigned> bits = zeroBits(op.operands[mode.index]->get(), width);
    if (!bits)
      return std::nullopt;
    terms.push_back(*bits + mode.scale);
  }
  if (mode.has_address && mode.address.offset)
    terms.push_back(bitLength(mode.address.offset));
  if (terms.empty())
    return std::nullopt;
  return *max_element(terms) + terms.size() - 1;
}

// The bits an extension reads, whether it extends with the sign, and the
// width it writes; false for any other opcode. Register says whether the
// source is a register.
static bool getExtension(MOpcode Opcode, unsigned &Read, bool &is_signed, unsigned &Width, bool &reg) {
  switch (Opcode) {
#define EXTENSION(NAME, READ, SIGNED, WIDTH)                                                                           \
  case MOpcode::NAME##rr##READ:                                                                                        \
  case MOpcode::NAME##rm##READ:                                                                                        \
    Read = READ;                                                                                                       \
    is_signed = SIGNED;                                                                                                \
    Width = WIDTH;                                                                                                     \
    reg = Opcode == MOpcode::NAME##rr##READ;                                                                           \
    return true;
    EXTENSION(MOVZX32, 8, false, 64)
    EXTENSION(MOVZX32, 16, false, 64)
    EXTENSION(MOVSX32, 8, true, 32)
    EXTENSION(MOVSX32, 16, true, 32)
    EXTENSION(MOVSX64, 8, true, 64)
    EXTENSION(MOVSX64, 16, true, 64)
    EXTENSION(MOVSX64, 32, true, 64)
#undef EXTENSION
  default:
    return false;
  }
}

// The immediate of op as a number; false if it is the address of a symbol.
static bool getImmediate(const Operation &op, uint64_t &immediate) {
  const Property &source = op.props[op.name->findSpec(OperandSpec::Immediate)->field];
  if (source.is_address)
    return false;
  immediate = source.integer;
  return true;
}

Extensions KnownExtensions::ofResult(const Value &result) {
  const Operation &op = *result.getDefiningOperation();
  MOpcode opcode = op.name->opcode;
  Extensions known;
  // Any write to a 32-bit register clears bits 32 to 63.
  if (result.type.isRegister() && result.type.sub_reg == sub_32bit)
    known.push_back({32, false});
  auto is_result = [&](int index) { return op.results[index < 0 ? op.results.size() + index : index] == &result; };
  auto source = [&](unsigned index) -> const Value * { return op.operands[index]->get(); };
  unsigned read, width;
  bool is_signed, reg;
  uint64_t immediate;
  if (getExtension(opcode, read, is_signed, width, reg)) {
    known.push_back({read, is_signed, width});
    if (!reg)
      return known;
    // A fact within the bits read survives the extension.
    if (const Value *operand0 = source(0))
      for (const ExtensionFact &fact : facts(*operand0))
        if (fact.bits < read && fact.width >= read && (fact.sign == is_signed || (is_signed && !fact.sign)))
          known.push_back({fact.bits, fact.sign, width});
    return known;
  }
  switch (opcode) {
  case MOpcode::SETCCr:
    known.push_back({1, false, 8});
    break;
  case MOpcode::AND32rr:
  case MOpcode::AND64rr:
  case MOpcode::OR32rr:
  case MOpcode::OR64rr:
  case MOpcode::XOR32rr:
  case MOpcode::XOR64rr: {
    if (!is_result(0))
      break;
    bool conjunction = opcode == MOpcode::AND32rr || opcode == MOpcode::AND64rr;
    width = opcode == MOpcode::AND32rr || opcode == MOpcode::OR32rr || opcode == MOpcode::XOR32rr ? 32 : 64;
    std::optional<unsigned> first = zeroBits(source(0), width);
    std::optional<unsigned> second = zeroBits(source(1), width);
    // A conjunction is zero where either source is, the others where both.
    if (conjunction && (first || second))
      known.push_back({std::min(first.value_or(64), second.value_or(64)), false});
    else if (!conjunction && first && second)
      known.push_back({std::max(*first, *second), false});
    break;
  }
  case MOpcode::MOV32ri:
  case MOpcode::MOV64ri32:
  case MOpcode::MOV64ri: {
    if (!getImmediate(op, immediate))
      break;
    // A constant is extended from as few bits as it needs.
    width = opcode == MOpcode::MOV32ri ? 32 : 64;
    uint64_t mask = width == 32 ? 0xFFFFFFFF : ~uint64_t(0);
    immediate &= mask;
    if (immediate < uint64_t(1) << (width - 1))
      known.push_back({bitLength(immediate), false});
    else
      known.push_back({bitLength(~immediate & mask) + 1, true, width});
    break;
  }
  case MOpcode::AND32ri:
  case MOpcode::AND64ri32:
    if (is_result(0) && getImmediate(op, immediate)) {
      if (opcode == MOpcode::AND32ri)
        immediate &= 0xFFFFFFFF;
      if (opcode == MOpcode::AND32ri || immediate < uint64_t(1) << 31)
        known.push_back({bitLength(immediate), false});
    }
    break;
  case MOpcode::IMUL32rr:
  case MOpcode::IMUL32rri:
  case MOpcode::ADD32rr:
  case MOpcode::ADD32ri: {
    if (!is_result(0))
      break;
    // A product fits in the sum of the widths of its factors; a sum needs at
    // most one bit more than its widest input.
    std::optional<unsigned> left = zeroBits(source(0), 32);
    std::optional<unsigned> right;
    if (opcode == MOpcode::IMUL32rri || opcode == MOpcode::ADD32ri) {
      if (getImmediate(op, immediate))
        right = bitLength(immediate & 0xFFFFFFFF);
    } else {
      right = zeroBits(source(1), 32);
    }
    if (left && right) {
      bool product = opcode == MOpcode::IMUL32rr || opcode == MOpcode::IMUL32rri;
      unsigned bits = product ? *left + *right : std::max(*left, *right) + 1;
      if (bits < 32)
        known.push_back({bits, false});
    }
    break;
  }
  case MOpcode::SHR32ri:
  case MOpcode::SHR64ri: {
    if (!is_result(0) || !getImmediate(op, immediate))
      break;
    width = opcode == MOpcode::SHR32ri ? 32 : 64;
    unsigned count = immediate % width;
    // The shift clears the bits it shifts in and moves a zero extension of
    // its operand down.
    std::optional<unsigned> bits = zeroBits(source(0), width);
    if (bits)
      bits = *bits > count ? *bits - count : 0;
    if (count && (!bits || *bits > width - count))
      bits = width - count;
    if (bits && *bits < width)
      known.push_back({*bits, false});
    break;
  }
  case MOpcode::SHL32ri:
  case MOpcode::SHL64ri: {
    if (!is_result(0) || !getImmediate(op, immediate))
      break;
    width = opcode == MOpcode::SHL32ri ? 32 : 64;
    unsigned count = immediate % width;
    std::optional<unsigned> bits = zeroBits(source(0), width);
    if (bits && *bits + count < width)
      known.push_back({*bits + count, false});
    break;
  }
  case MOpcode::LEA64_32r:
  case MOpcode::LEA64r: {
    width = opcode == MOpcode::LEA64_32r ? 32 : 64;
    const AddressMode &mode = op.props[op.name->findSpec(OperandSpec::Address)->field].address;
    std::optional<unsigned> bits = leaZeroBits(op, mode, width);
    if (bits && *bits < width)
      known.push_back({*bits, false});
    break;
  }
  case MOpcode::SAR32ri:
  case MOpcode::SAR64ri:
    if (is_result(0) && getImmediate(op, immediate)) {
      width = opcode == MOpcode::SAR32ri ? 32 : 64;
      if (unsigned count = immediate % width)
        known.push_back({width - count, true, width});
    }
    break;
  default:
    break;
  }
  return known;
}

void widenSignExtendedX86Arguments(MIFunction &f) {
  KnownExtensions known;
  for (Block *b : f.blocks)
    for (Value *argument : b->arguments) {
      Constraint &type = argument->type;
      if (type.kind != Constraint::RegClass)
        continue;
      switch (type.sub_reg) {
      case sub_8bit:
      case sub_16bit:
      case sub_32bit:
        break;
      default:
        continue;
      }
      if (any_of(known.facts(*argument),
                 [](const ExtensionFact &fact) { return fact.sign && fact.bits <= 32 && 32 < fact.width; }))
        type.sub_reg = 0;
    }
}
} // namespace lamvil::mir
