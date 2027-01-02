//===- InstructionSelector.cpp - Values, control flow and calls for -O2 ---===//
#include "CodeGen/InstructionSelector.h"
#include "CodeGen/VariablePlaces.h"

namespace lamvil {
//===----------------------------------------------------------------------===//
// Values
//===----------------------------------------------------------------------===//

std::optional<MMem> InstructionSelector::frameRecord(OpId depth, MOpcode load) {
  if ((*f)[depth].opc != Opcode::ConstInt || f->constBits(depth) > 0xffff) {
    fail("frame depth");
    return {};
  }
  out->has_frame_record = true;
  const uint32_t object =
      out->frame.push({.size = 16, .align = 3, .is_fixed = true, .is_immutable = true, .offset = -16});
  MMem record{.base_kind = MMem::Frame, .base = object, .align = 3, .size = 8};
  for (uint64_t i = f->constBits(depth); i--;)
    record = {.base_kind = MMem::Reg, .base = make(RegClass::GR64, load, {mem(record)}), .align = 3, .size = 8};
  return record;
}

void InstructionSelector::failIntrinsic(Intrinsic kind) {
  static constexpr const char *names[] = {
#define INTRINSIC(Name, LLVMName) #LLVMName,
#include "IR/Intrinsics.def"
  };
  // The kinds behind those of the list have no name.
  const size_t i = size_t(kind) - 1;
  if (failure.empty())
    failure = std::string("intrinsic ") + (i < std::size(names) ? names[i] : "unknown");
}

void InstructionSelector::failType(const char *reason, TypeId t) {
  static const char *const names[] = {"void",  "integer", "float",        "pointer",     "vector", "struct",
                                      "bytes", "other",   "wide integer", "long double", "array"};
  if (failure.empty())
    failure = std::string(reason) + " " + names[unsigned(m.types[t].kind)];
}

PartTy InstructionSelector::scalarTy(OpId v) {
  const ValueTy &ty = typeOf(v);
  if (ty.isScalar() && m.types[(*f)[v].type].kind != TypeKind::Vector)
    return ty.parts[0];
  failType("type", (*f)[v].type);
  return i64;
}

// Whether the call is one of a function of <fenv.h>, or is inline assembly that names MXCSR, FPCR or FPSR.
static bool accessesFloatEnvironment(const Func &f, const ModuleInfo &m, OpId op) {
  const CallInfo &call = m.calls[f[op].extra];
  if (call.kind == Intrinsic::InlineAsm && call.assembly != ~0u) {
    const std::string_view text = m.assembly[call.assembly].text;
    return text.find("mxcsr") != text.npos || text.find("fpcr") != text.npos || text.find("fpsr") != text.npos;
  }
  const Op &callee = f[f.operands(op).back()];
  if (call.kind != Intrinsic::None || callee.opc != Opcode::ConstSymbol)
    return false;
  const std::string_view name = m.symbols[callee.extra].name;
  return name.starts_with("fe") &&
         (name == "fesetround" || name == "fegetround" || name == "fesetenv" || name == "fegetenv" ||
          name == "feholdexcept" || name == "feupdateenv" || name == "feclearexcept" || name == "fetestexcept" ||
          name == "feraiseexcept" || name == "fegetexceptflag" || name == "fesetexceptflag");
}

RegClass InstructionSelector::classOf(PartTy ty) const {
  if (ty.is_fp)
    return ty.size == 4 ? RegClass::FR32 : ty.size == 8 ? RegClass::FR64 : RegClass::VR128;
  return ty.bits == 1 ? traits.bool_class : ty.bits <= 32 ? RegClass::GR32 : RegClass::GR64;
}

std::optional<uint64_t> InstructionSelector::constInt(OpId v) {
  const Op &def = (*f)[v];
  if (def.opc == Opcode::ConstNull && m.types[def.type].kind == TypeKind::Ptr)
    return 0;
  if (def.opc != Opcode::ConstInt || m.types[def.type].kind != TypeKind::Int)
    return std::nullopt;
  return f->constBits(v);
}

std::optional<uint64_t> InstructionSelector::lowConstInt(OpId v) {
  const Op &def = (*f)[v];
  if (def.opc == Opcode::ConstInt)
    return f->constBits(v);
  if (def.opc != Opcode::ConstOpaque || !m.symbols[def.extra].data || m.symbols[def.extra].num_relocs)
    return std::nullopt;
  uint64_t bits;
  memcpy(&bits, m.symbols[def.extra].data, 8);
  return bits;
}

InstructionSelector::Part InstructionSelector::resolve(OpId v, unsigned part, bool *is_only_use) {
  for (;;) {
    if (is_only_use)
      *is_only_use &= f->hasOneUse(v);
    const Op &def = (*f)[v];
    switch (def.opc) {
    case Opcode::Trunc:
    case Opcode::PtrToInt:
    case Opcode::PtrToAddr:
    case Opcode::IntToPtr:
    case Opcode::BitCast: {
      OpId from = f->operand(v, 0);
      const ValueTy a = typeOf(from), b = typeOf(v);
      if (!a.isScalar() || !b.isScalar() || classOf(a.parts[0]) != classOf(b.parts[0]) ||
          b.parts[0].bits > a.parts[0].bits || (b.parts[0].bits == 1 && a.parts[0].bits != 1))
        return {v, part};
      v = from;
      continue;
    }
    case Opcode::Freeze:
      if (isConstant((*f)[f->operand(v, 0)].opc) || (typeOf(v).parts[0].bits == 1 && !isZeroOrOne(f->operand(v, 0))))
        return {v, part};
      v = f->operand(v, 0);
      continue;
    case Opcode::ExtractValue:
    case Opcode::InsertValue: {
      OpId agg = f->operand(v, 0);
      const ValueTy whole = typeOf(def.opc == Opcode::InsertValue ? v : agg);
      const ValueTy member = typeOf(def.opc == Opcode::InsertValue ? f->operand(v, 1) : v);
      if (whole.in_memory || member.in_memory)
        return {v, part};
      uint64_t offset = 0;
      TypeId t = (*f)[agg].type;
      for (uint32_t n : f->words(v)) {
        const TypeInfo &type = m.types[t];
        if (type.kind == TypeKind::Struct) {
          Field field = m.fields[type.first_field + n];
          offset += field.offset, t = field.type;
        } else {
          t = type.element, offset += n * m.types[t].size;
        }
      }
      unsigned first = 0;
      while (first != whole.num_parts && whole.offsets[first] != offset)
        ++first;
      if (def.opc == Opcode::ExtractValue)
        v = agg, part += first;
      else if (part >= first && part < first + member.num_parts)
        v = f->operand(v, 1), part -= first;
      else
        v = agg;
      continue;
    }
    case Opcode::Call: {
      Intrinsic kind = m.calls[def.extra].kind;
      if (kind != Intrinsic::Expect && kind != Intrinsic::ExpectWithProbability &&
          kind != Intrinsic::LaunderInvariantGroup)
        return {v, part};
      v = f->operand(v, 0);
      continue;
    }
    case Opcode::UDiv:
    case Opcode::SDiv:
    case Opcode::URem:
    case Opcode::SRem:
      if (division_of[v] != OpId::None)
        return {division_of[v], 1};
      return {v, part};
    default:
      return {v, part};
    }
  }
}

MReg InstructionSelector::reg(OpId v, unsigned part) {
  Part x = resolve(v, part);
  const Op &def = (*f)[x.v];
  const ValueTy &ty = typeOf(x.v);
  if (ty.in_memory || (x.part >= ty.num_parts && !(x.part == 1 && ty.num_parts == 1))) {
    failType("value of a", def.type);
    return newReg(RegClass::GR64);
  }
  MReg &r = regOf(x.v, x.part);
  if (!r) {
    // The second result of a division has the type of the first.
    r = newReg(classOf(ty.parts[x.part < ty.num_parts ? x.part : 0]));
    if (isConstant(def.opc) || isFrameObject(x.v))
      remat_index[indexOf(x.v, x.part)] = remats.push({x.v, x.part, r, current_group});
  } else if (isConstant(def.opc) || isFrameObject(x.v)) {
    // The groups with higher numbers come first.
    uint32_t &group = remats[remat_index[indexOf(x.v, x.part)]].group;
    group = std::max(group, current_group);
  }
  return r;
}

void InstructionSelector::define(OpId op, MReg r, unsigned part) {
  MReg to = regOf(op, part);
  if (!to)
    return;
  if (out->insts.size() > started_at && out->insts.back().num_operands) {
    MOperand &d = out->operands[out->insts.back().first_operand];
    if (d.kind == MOperand::Def && d.index == r) {
      d.index = to;
      return;
    }
  }
  copy(to, use(r));
}

MReg InstructionSelector::result(OpId op, unsigned part) {
  MReg &r = regOf(op, part);
  if (!r) {
    const ValueTy &ty = typeOf(op);
    r = newReg(classOf(ty.parts[part < ty.num_parts ? part : 0]));
  }
  return r;
}

MOperand InstructionSelector::low(MReg r, unsigned size) {
  RegClass c = classOf(r);
  unsigned whole = c == RegClass::GR8 ? 1 : c == RegClass::GR16 ? 2 : c == RegClass::GR32 ? 4 : 8;
  return use(r, size == whole ? SubReg::None : size == 1 ? SubReg::Low8 : size == 2 ? SubReg::Low16 : SubReg::Low32);
}

MReg InstructionSelector::zeroExtend32(MReg r) { return make(RegClass::GR64, MOpcode::SUBREG_TO_REG, {use(r)}); }

MReg InstructionSelector::anyExtend32(MReg r) {
  if (classOf(r) == RegClass::GR64)
    return r;
  return make(RegClass::GR64, MOpcode::ANYEXT, {use(r)});
}

bool InstructionSelector::isZeroExtended(OpId v) {
  auto check = [&](auto &self, OpId v, unsigned depth) -> bool {
    unsigned bits = m.types[(*f)[v].type].bits;
    // What a truncation leaves out need not be zero.
    for (; (*f)[v].opc == Opcode::Trunc && (*f)[v].flags & NUW; bits = m.types[(*f)[v].type].bits)
      v = f->operand(v, 0);
    v = opOf(v);
    const Op &def = (*f)[v];
    if (m.types[def.type].bits != bits || bits > 32)
      return false;
    if (bits == 32)
      return true;
    switch (def.opc) {
    case Opcode::ConstInt:
    case Opcode::ZExt:
    case Opcode::LShr:
    case Opcode::UDiv:
    case Opcode::URem:
      return true;
    case Opcode::Load:
      return typeOf(v).parts[0].hasExactSize();
    case Opcode::And:
      return constInt(f->operand(v, 1)) ||
             (depth && (self(self, f->operand(v, 0), depth - 1) || self(self, f->operand(v, 1), depth - 1)));
    case Opcode::Or:
    case Opcode::Xor:
      return depth && self(self, f->operand(v, 0), depth - 1) && self(self, f->operand(v, 1), depth - 1);
    case Opcode::Select:
      return depth && self(self, f->operand(v, 1), depth - 1) && self(self, f->operand(v, 2), depth - 1);
    case Opcode::Arg:
      for (const ABIPart &p : argsOf(sig))
        if (p.value == def.extra)
          return p.extension == Extension::Zero;
      return false;
    case Opcode::Call:
      // On x86-64, the functions of gcc leave the upper bits of a result undefined.
      return m.target.isAArch64() && m.calls[def.extra].kind == Intrinsic::None &&
             m.abis[m.calls[def.extra].abi].result == Extension::Zero;
    default:
      return false;
    }
  };
  const Op &def = (*f)[v];
  const bool is_loaded_bool = def.opc == Opcode::Trunc && def.flags & NUW;
  return (m.types[def.type].bits > 1 || is_loaded_bool) && check(check, v, 2);
}

bool InstructionSelector::isZeroOrOne(OpId v, unsigned depth) const {
  const Op &def = (*f)[v];
  auto is_operand = [&](unsigned i) { return depth && isZeroOrOne(f->operand(v, i), depth - 1); };
  switch (def.opc) {
  case Opcode::ICmp:
  case Opcode::FCmp:
  case Opcode::ConstInt:
  case Opcode::Freeze:
    return true;
  case Opcode::Trunc:
    return !(def.flags & NUW);
  case Opcode::And:
    return is_operand(0) || is_operand(1);
  case Opcode::Or:
  case Opcode::Xor:
    return is_operand(0) && is_operand(1);
  case Opcode::Select:
    return is_operand(0) && is_operand(1) && is_operand(2);
  default:
    return false;
  }
}

// Whether the sign bit of `v`, of 32 bits, is known to be 0.
bool InstructionSelector::isNonNegative(OpId v) {
  v = opOf(v);
  const Op &def = (*f)[v];
  switch (def.opc) {
  case Opcode::ZExt:
    return m.types[(*f)[f->operand(v, 0)].type].bits < 32;
  case Opcode::And: {
    std::optional<uint64_t> c = constInt(f->operand(v, 1));
    return c && !(*c >> 31);
  }
  case Opcode::LShr: {
    std::optional<uint64_t> c = constInt(f->operand(v, 1));
    return c && *c;
  }
  default:
    return false;
  }
}

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

uint32_t InstructionSelector::frameObject(uint64_t size, unsigned align) {
  return out->frame.push({.size = size, .align = uint8_t(align)});
}

MMem InstructionSelector::constantMem(uint64_t lo, uint64_t hi, uint8_t size) {
  MConstant c{lo, hi, size};
  uint32_t n = std::find(out->constants.begin(), out->constants.end(), c) - out->constants.begin();
  if (n == out->constants.size())
    out->constants.push(c);
  return {.base_kind = MMem::Constant, .base = n, .align = uint8_t(log2Of(size)), .is_invariant = true, .size = size};
}

bool InstructionSelector::isOnlyAddress(OpId op) {
  if (address_only[op])
    return address_only[op] == 1;
  bool result = true;
  for (UseRef u : f->uses(op)) {
    const Op &def = (*f)[u.user];
    result &= def.opc == Opcode::Load || (def.opc == Opcode::Store && u.n == 1) ||
              (def.opc == Opcode::GEP && !u.n && constInt(f->operand(u.user, 1)));
  }
  address_only[op] = result ? 1 : 2;
  return result;
}

bool InstructionSelector::foldsLoad(OpId v) {
  if (num_shared)
    return false;
  // Each op on the way has no other user.
  while (!isConstant((*f)[v].opc) && f->hasOneUse(v) && (*f)[v].opc != Opcode::Load) {
    Opcode opc = (*f)[v].opc;
    if (opc != Opcode::BitCast && opc != Opcode::IntToPtr && opc != Opcode::PtrToInt && opc != Opcode::Freeze &&
        opc != Opcode::Trunc)
      return false;
    OpId from = f->operand(v, 0);
    if (!typeOf(from).isScalar() || !typeOf(v).isScalar())
      return false;
    // The low bytes come first.
    if (opc == Opcode::Trunc ? !typeOf(v).parts[0].hasExactSize() : typeOf(from).size != typeOf(v).size)
      return false;
    v = from;
  }
  const Op &def = (*f)[v];
  if (def.opc != Opcode::Load || !f->hasOneUse(v) || def.flags & Volatile || def.block != (*f)[root].block ||
      epoch[v] != epoch[root])
    return false;
  const ValueTy &ty = typeOf(v);
  return ty.isScalar() && ty.parts[0].hasExactSize();
}

std::optional<unsigned> InstructionSelector::fusedOperand(OpId op) const {
  for (unsigned i : {0u, 1u}) {
    const OpId v = f->operand(op, i);
    const Op &def = (*f)[v];
    if (def.opc == Opcode::FMul && def.flags & (*f)[op].flags & Contract && f->hasOneUse(v) &&
        def.block == (*f)[op].block)
      return i;
  }
  return std::nullopt;
}

//===----------------------------------------------------------------------===//
// Patterns
//===----------------------------------------------------------------------===//

// v + d instead of the phi `v`, where the first is computed already: comparing
// it with `c` + d ends the live range of `v` earlier. Changes `c`.
OpId InstructionSelector::incrementOf(OpId v, Pred p, uint64_t &c) {
  if ((*f)[v].opc != Opcode::Phi || !isTerminator((*f)[root].opc))
    return v;
  unsigned bits = m.types[(*f)[v].type].bits, num = 0;
  bool is_equality = p == Pred::EQ || p == Pred::NE, is_signed = p >= Pred::SGT;
  for (UseRef u : f->uses(v)) {
    const Op &def = (*f)[u.user];
    if (++num == 8)
      break;
    if (def.opc != Opcode::Add || def.block != (*f)[root].block || !isRequested(u.user))
      continue;
    std::optional<uint64_t> d = constInt(f->operand(u.user, 1));
    if (!d)
      continue;
    uint64_t sum = (*d + c) & (~uint64_t(0) >> (64 - bits));
    int64_t x = signExtend(c, bits), y = signExtend(*d, bits), z;
    if (is_equality || (is_signed ? def.flags & NSW && !__builtin_add_overflow(x, y, &z) && z == signExtend(sum, bits)
                                  : def.flags & NUW && sum >= c)) {
      c = sum;
      return u.user;
    }
  }
  return v;
}

bool InstructionSelector::isOverflow(OpId op) {
  const Op &def = (*f)[op];
  if (def.opc != Opcode::Call)
    return false;
  Intrinsic kind = m.calls[def.extra].kind;
  return kind >= Intrinsic::SAddOverflow && kind <= Intrinsic::UMulOverflow && !isWide(f->operand(op, 0));
}

std::optional<InstructionSelector::Cond> InstructionSelector::overflowCondition(OpId v) {
  UseRef only = *f->uses(v).begin();
  Part x = resolve(v);
  if (!x.part || !f->hasOneUse(v) || only.user != root || !isOverflow(x.v) || is_done[x.v])
    return std::nullopt;
  // Nothing in between can need the other result.
  for (OpId op = f->prev(root); op != x.v; op = f->prev(op))
    if (op == OpId::None || resolve(op).v == op)
      return std::nullopt;
  is_done[x.v] = true;
  return selectOverflow(x.v);
}

// A value with the bits of `n` that count for a shift of `bits` bits.
OpId InstructionSelector::skipCountMask(OpId n, unsigned bits) {
  for (;;) {
    n = opOf(n);
    const Op &def = (*f)[n];
    if ((def.opc == Opcode::ZExt || def.opc == Opcode::SExt) && m.types[(*f)[f->operand(n, 0)].type].bits >= 8) {
      n = f->operand(n, 0);
      continue;
    }
    if (def.opc != Opcode::And || bits < 32)
      return n;
    // The instruction does the same.
    std::optional<uint64_t> c = constInt(f->operand(n, 1));
    if (!c || (*c & (bits - 1)) != bits - 1)
      return n;
    n = f->operand(n, 0);
  }
}

InstructionSelector::Rotation InstructionSelector::matchRotation(OpId op, unsigned bits) {
  OpId l = f->operand(op, 0), r = f->operand(op, 1);
  if ((*f)[l].opc != Opcode::Shl)
    std::swap(l, r);
  if ((*f)[l].opc != Opcode::Shl || (*f)[r].opc != Opcode::LShr || !f->hasOneUse(l) || !f->hasOneUse(r) ||
      f->operand(l, 0) != f->operand(r, 0))
    return {};
  const OpId x = f->operand(l, 0), a = skipCountMask(f->operand(l, 1), bits), b = skipCountMask(f->operand(r, 1), bits);
  // Whether the counts `n` and `other` add up to a multiple of the size.
  auto is_rest = [&](OpId n, OpId other) {
    const std::optional<uint64_t> c = (*f)[n].opc == Opcode::Sub ? constInt(f->operand(n, 0)) : std::nullopt;
    return c && *c % bits == 0 && skipCountMask(f->operand(n, 1), bits) == other;
  };
  const std::optional<uint64_t> ca = constInt(a), cb = constInt(b);
  if ((ca && cb && *ca + *cb == bits) || is_rest(b, a))
    return {x, a, true};
  if (is_rest(a, b))
    return {x, b, false};
  return {};
}

using u128 = unsigned __int128;

// `x` / `d` by multiplication (Granlund and Montgomery), where `d` is no
// power of two.
MReg InstructionSelector::divideBy(MReg x, uint64_t d, bool is_signed, bool is64) {
  unsigned bits = is64 ? 64 : 32;
  // The least s so that (x * multiplier) >> (bits + s) is the quotient for all
  // numbers of bits - slack bits.
  u128 multiplier;
  auto choose = [&](uint64_t divisor, unsigned slack) {
    for (unsigned s = 0;; ++s) {
      u128 power = u128(1) << (bits + s);
      multiplier = power / divisor + 1;
      if (multiplier * divisor - power <= u128(1) << (s + slack))
        return s;
    }
  };
  auto shift_product = [&](MReg product, Opcode opc, unsigned s) {
    return make(RegClass::GR32, MOpcode::COPY, {use(shift(opc, product, 32 + s, true), SubReg::Low32)});
  };
  if (is_signed) {
    int64_t sd = signExtend(d, bits);
    unsigned s = choose(sd < 0 ? 0 - uint64_t(sd) : sd, 1);
    MReg q =
        is64 ? mulHigh(x, uint64_t(multiplier), true) : shift_product(mulWide(x, multiplier, true), Opcode::AShr, s);
    if (is64 && multiplier >> 63)
      q = arithmetic(Opcode::Add, q, x, true);
    q = addShifted(is64 ? shift(Opcode::AShr, q, s, true) : q, x, bits - 1, is64);
    return sd < 0 ? multiply(q, -1, is64) : q;
  }
  if (d >> (bits - 1)) {
    // The quotient is 0 or 1.
    Cond is_one = compareInt(x, signExtend(d, bits), is64, Pred::UGE);
    MReg q = newReg(traits.bool_class);
    setCC(q, is_one);
    return extend(q, PartTy{1, 1, false}, /*is_signed=*/false, bits);
  }
  auto high = [&](MReg r, uint64_t by, unsigned s) {
    return is64 ? shift(Opcode::LShr, mulHigh(r, by, false), s, true)
                : shift_product(mulWide(r, by, false), Opcode::LShr, s);
  };
  unsigned s = choose(d, 0);
  if (!(multiplier >> bits))
    return high(x, multiplier, s);
  // The multiplier has one more bit.
  if (!is64)
    return make(RegClass::GR32, MOpcode::COPY,
                {use(mulHigh(zeroExtend32(x), uint64_t(multiplier) << (32 - s), false), SubReg::Low32)});
  if (unsigned zeros = std::countr_zero(d)) {
    s = choose(d >> zeros, zeros);
    if (!(multiplier >> bits))
      return high(shift(Opcode::LShr, x, zeros, true), multiplier, s);
    s = choose(d, 0);
  }
  // q + (x - q) / 2 is (x + q) / 2 without overflow.
  MReg q = high(x, uint64_t(multiplier), 0);
  return shift(Opcode::LShr, addShifted(q, arithmetic(Opcode::Sub, x, q, true), 1, true), s - 1, true);
}

void InstructionSelector::selectDivision(OpId op, PartTy ty) {
  const Op &def = (*f)[op];
  bool is_signed = def.opc == Opcode::SDiv || def.opc == Opcode::SRem;
  bool is_rem = def.opc == Opcode::URem || def.opc == Opcode::SRem;
  bool is64 = ty.is64();
  unsigned bits = is64 ? 64 : 32;
  std::optional<uint64_t> k = constInt(f->operand(op, 1));
  if (!k || !*k)
    return selectDivisionBy(op, f->operand(op, 1), ty, is_signed, is_rem);
  uint64_t d = is_signed ? signExtend(*k, ty.bits) : *k;
  MReg x = extend(f->operand(op, 0), is_signed, bits);
  if (def.flags & Exact && !is_rem) {
    // Multiply by the inverse of the odd part.
    unsigned zeros = std::countr_zero(d);
    uint64_t odd = is_signed ? int64_t(d) >> zeros : d >> zeros, inverse = odd;
    for (unsigned i = 0; i != 5; ++i)
      inverse *= 2 - odd * inverse;
    return define(op, multiply(shift(is_signed ? Opcode::AShr : Opcode::LShr, x, zeros, is64), inverse, is64));
  }
  uint64_t magnitude = is_signed && int64_t(d) < 0 ? 0 - d : d;
  if (std::has_single_bit(magnitude)) {
    unsigned n = std::countr_zero(magnitude);
    if (!is_signed)
      return define(op, is_rem ? maskBits(x, d - 1, is64) : shift(Opcode::LShr, x, n, is64));
    if (is_rem)
      return define(op, n ? signedRemainder(x, n, is64) : intConstant(0, is64));
    // Round to zero.
    MReg y = shift(Opcode::AShr, n ? addToNegative(x, n, is64) : x, n, is64);
    return define(op, int64_t(d) < 0 ? multiply(y, -1, is64) : y);
  }
  MReg q = divideBy(x, is64 ? d : uint32_t(d), is_signed, is64);
  define(op, is_rem ? subtractProduct(x, q, d, is64) : q);
}

//===----------------------------------------------------------------------===//
// Instructions
//===----------------------------------------------------------------------===//

void InstructionSelector::emit(MOpcode opc, std::span<const MOperand> operands) {
  uint32_t first = out->operands.size();
  for (const MOperand &x : operands)
    out->operands.push(x);
  out->insts.push({opc, uint16_t(operands.size()), first, loc});
}

MReg InstructionSelector::make(RegClass c, MOpcode opc, std::initializer_list<MOperand> uses) {
  MReg r = newReg(c);
  uint32_t first = out->operands.size();
  out->operands.push(definition(r));
  for (const MOperand &x : uses)
    out->operands.push(x);
  out->insts.push({opc, uint16_t(uses.size() + 1), first, loc});
  return r;
}

//===----------------------------------------------------------------------===//
// Blocks
//===----------------------------------------------------------------------===//

void InstructionSelector::startBlock(uint32_t b) {
  started_block = b;
  started_at = out->insts.size();
}

void InstructionSelector::endBlock() {
  uint32_t count = out->insts.size() - started_at;
  if (started_block < rpo.size()) {
    groups.push({started_at, count});
    return;
  }
  while (bodies.size() <= started_block)
    bodies.push({});
  bodies[started_block] = {body_insts.size(), count};
  for (uint32_t i = 0; i != count; ++i)
    body_insts.push(started_at + i);
}

void InstructionSelector::addSucc(uint32_t from, uint32_t to, uint32_t weight) {
  MBlock &b = out->blocks[from];
  if (!b.num_succs)
    b.first_succ = out->succs.size();
  assert(b.first_succ + b.num_succs == out->succs.size() && "edges of another block in between");
  ++b.num_succs;
  out->succs.push({to, weight});
}

void InstructionSelector::addEdge(uint32_t from, BlockId to, uint32_t weight) {
  uint32_t target = block_of[to];
  const MBlock &b = out->blocks[from];
  for (uint32_t i = 0; i != b.num_succs; ++i)
    if (MSucc &s = out->succs[b.first_succ + i]; s.block == target) {
      s.weight += weight;
      return;
    }
  addSucc(from, target, weight);
  BlockId source = (*f)[root].block;
  edges.push({from, source, first_edge[to]});
  first_edge[to] = edges.size() - 1;
}

void InstructionSelector::requestPhiInputs(BlockId b) {
  std::span<const BlockId> succs = f->succs(b);
  for (uint32_t i = 0; i != succs.size(); ++i) {
    BlockId s = succs[i];
    if (std::find(succs.begin(), succs.begin() + i, s) != succs.begin() + i)
      continue;
    std::span<const BlockId> preds = f->preds(s);
    uint32_t n = std::find(preds.begin(), preds.end(), b) - preds.begin();
    for (OpId phi : f->phis(s)) {
      if (!f->hasUses(phi))
        continue;
      if (typeOf(phi).in_memory)
        return failType("phi of a", (*f)[phi].type);
      for (unsigned p = 0; p != typeOf(phi).num_parts; ++p) {
        uint32_t &first = first_phi_input[indexOf(phi, p)];
        MReg r = reg(f->operand(phi, n), p);
        first = phi_inputs.push({b, r, first});
      }
    }
  }
}

void InstructionSelector::emitPhis(BlockId b) {
  OwnedVec<MOperand> operands;
  for (OpId phi : f->phis(b)) {
    if (!f->hasUses(phi))
      continue;
    for (unsigned p = 0; p != typeOf(phi).num_parts; ++p) {
      operands.clear();
      operands.push(definition(result(phi, p)));
      // Both lists have the source blocks in the same order.
      uint32_t k = first_phi_input[indexOf(phi, p)];
      for (uint32_t e = first_edge[b]; e != ~0u; e = edges[e].next) {
        while (phi_inputs[k].source != edges[e].source)
          k = phi_inputs[k].next;
        operands.push(use(phi_inputs[k].reg));
        operands.push(block(edges[e].from));
      }
      emit(operands.size() == 1 ? MOpcode::IMPLICIT_DEF : MOpcode::PHI, operands);
    }
  }
}

void InstructionSelector::addRecords(uint32_t list) {
  if (out->has_value_records && list != ~0u)
    record_lists.push({list, groups.size() - 1});
}

void InstructionSelector::selectBlock(BlockId b) {
  uint32_t number = block_of[b], writes = 0, num_blocks = out->blocks.size();
  for (OpId op : f->ops(b)) {
    const Op &def = (*f)[op];
    epoch[op] = writes;
    if (def.opc == Opcode::Call || def.opc == Opcode::Invoke)
      writes += m.calls[def.extra].writes || m.calls[def.extra].kind >= Intrinsic::AtomicLoad;
    else
      writes += def.opc == Opcode::Store || (def.opc == Opcode::Load && def.flags & Volatile);
  }
  beginBlock(b);
  groups.clear();
  remats.clear();
  root = f->last(b);
  loc = f->attachments[root].loc;
  // The inputs of phis first, as an invoke can define one.
  current_group = 1;
  requestPhiInputs(b);
  current_group = 0;
  startBlock(number);
  selectTerminator(root);
  endBlock();
  groups.push({0, 0});
  record_lists.clear();
  OpId op = f->prev(root);
  for (; op != OpId::None && (*f)[op].opc != Opcode::Phi && !failed(); op = f->prev(op)) {
    const Op &def = (*f)[op];
    addRecords(f->recordsAfter(op));
    if (is_done[op] || isFrameObject(op) || (!isRequested(op) && isRemovable(m, def)))
      continue;
    root = op;
    loc = f->attachments[op].loc;
    current_group = groups.size();
    startBlock(number);
    selectOp(op);
    endBlock();
  }
  for (; op != OpId::None; op = f->prev(op))
    addRecords(f->recordsAfter(op));
  addRecords(f->recordsAt(b));
  const uint32_t first_group = groups.size() - 1;
  if (b == BlockId(0)) {
    loc = 0;
    current_group = groups.size();
    startBlock(number);
    // Debuggers show also the parameters that nothing reads. One of 1 bit would need an `and`.
    if (out->has_value_records)
      for (const ABIPart &p : argsOf(sig))
        if (p.reg != NoReg && !p.is_byval && !p.in_memory && p.ty.bits != 1)
          reg(OpId(p.value), p.part);
    selectArguments();
    endBlock();
  }
  if (failed())
    return;
  std::stable_sort(remats.begin(), remats.end(),
                   [](const Rematerialized &x, const Rematerialized &y) { return x.group > y.group; });
  uint32_t first = body_insts.size();
  const Rematerialized *next = remats.begin();
  for (uint32_t g = groups.size(); g--;) {
    // The debug location is that of the first user.
    loc = groups[g].count ? out->insts[groups[g].first].loc : 0;
    for (; !record_lists.empty() && record_lists.back().group == g; record_lists.pop())
      f->forEachRecord(record_lists.back().list, [&](const DebugRecord &r) {
        body_insts.push(out->insts.size());
        emit(MOpcode::DBG_VALUE, {imm(&r - f->allRecords().data()), use(no_mreg), imm(g == first_group)});
      });
    for (; next != remats.end() && next->group == g; ++next) {
      uint32_t at = out->insts.size();
      rematerialize(*next);
      for (; at != out->insts.size(); ++at)
        body_insts.push(at);
    }
    for (uint32_t i = 0; i != groups[g].count; ++i)
      body_insts.push(groups[g].first + i);
  }
  bodies[number] = {first, body_insts.size() - first};
  extra_blocks[number] = {num_blocks, out->blocks.size() - num_blocks};
  for (const Rematerialized &x : remats)
    regOf(x.v, x.part) = 0;
}

// Lays out the blocks, with the phis, and copies 32-bit values whose upper half
// is not known before they are used as 64 bits.
void InstructionSelector::finish() {
  OwnedVec<MOpcode> def_of;
  def_of.assign(out->vregs.size(), MOpcode::COPY);
  for (const MInst &i : out->insts)
    for (const MOperand &x : out->operandsOf(i))
      if (x.kind == MOperand::Def && x.index >= first_virtual)
        def_of[x.index - first_virtual] = i.opc;
  while (bodies.size() < out->blocks.size())
    bodies.push({});
  for (uint32_t b = 0; b != rpo.size(); ++b) {
    out->layout.push(b);
    for (uint32_t i = 0; i != extra_blocks[b].count; ++i)
      out->layout.push(extra_blocks[b].first + i);
  }
  for (uint32_t b = 0; b != out->blocks.size(); ++b) {
    uint32_t first = out->order.size();
    loc = 0;
    if (b < rpo.size()) {
      uint32_t at = out->insts.size();
      emitPhis(rpo[b]);
      for (; at != out->insts.size(); ++at)
        out->order.push(at);
    }
    for (uint32_t j = 0; j != bodies[b].count; ++j) {
      uint32_t i = body_insts[bodies[b].first + j];
      if (out->insts[i].opc == MOpcode::DBG_VALUE) {
        // All registers are known by now.
        MOperand *x = &out->operands[out->insts[i].first_operand];
        const DebugRecord &r = f->allRecords()[x[0].imm];
        if (const uint64_t size = bytesOfValue(*f, m, r))
          if (const Part value = resolve(r.value); !typeOf(value.v).in_memory)
            if (const MReg reg = regOf(value.v, value.part); reg && (size <= 8 || classOf(reg) == RegClass::VR128))
              x[1].index = reg;
      } else if (out->insts[i].opc == MOpcode::SUBREG_TO_REG) {
        MOperand &x = out->operands[out->insts[i].first_operand + 1];
        MOpcode opc = def_of[x.index - first_virtual];
        if (opc == MOpcode::COPY || opc == MOpcode::PHI || opc == MOpcode::IMPLICIT_DEF || opc == MOpcode::ANYEXT) {
          loc = out->insts[i].loc;
          MReg r = newReg(RegClass::GR32), from = x.index;
          x.index = r;
          out->order.push(out->insts.size());
          emit(traits.move32, {definition(r), use(from)});
        }
      }
      out->order.push(i);
    }
    out->blocks[b].first = first;
    out->blocks[b].num_insts = out->order.size() - first;
  }
}

std::string InstructionSelector::select(const Func &fn, uint32_t i, MFunction &result) {
  f = &fn, info = &m.functions[i], out = &result;
  failure.clear();
  out->clear();
  arg_types.clear();
  for (uint32_t a = 0; a != f->num_args; ++a)
    arg_types.push((*f)[OpId(a)].type);
  uint32_t size = abi_parts.size();
  sig = computeSignature(info->result, m.abis[info->abi]);
  if (info->unsupported)
    sig.unsupported = info->unsupported;
  if (sig.unsupported)
    return std::string("function ") + sig.unsupported;

  rpo = Vec<BlockId>();
  temp.reset();
  computeRPO(*f, temp, rpo);
  block_of.assign(f->numBlocks(), ~0u);
  for (uint32_t j = 0; j != rpo.size(); ++j)
    block_of[rpo[j]] = j, out->blocks.push({});
  bodies.assign(rpo.size(), {});
  extra_blocks.assign(rpo.size(), {});
  body_insts.clear(), edges.clear(), phi_inputs.clear();
  first_edge.assign(f->numBlocks(), ~0u);
  pad_index.assign(f->numBlocks(), ~0u);
  value_regs.assign(traits.max_parts * f->numOps(), 0);
  remat_index.assign(traits.max_parts * f->numOps(), 0);
  first_phi_input.assign(traits.max_parts * f->numOps(), ~0u);
  epoch.assign(f->numOps(), 0);
  address_only.assign(f->numOps(), 0);
  division_of.assign(f->numOps(), OpId::None);
  is_done.assign(f->numOps(), false);
  out->frame_index.assign(f->numOps(), ~0u);
  num_shared = 0;
  sret_arg = OpId::None;
  kept.clear();
  weights.compute(*f, m);

  const ABIInfo &abi = m.abis[info->abi];
  out->module = &m;
  out->describes_calls = info->subprogram != ~0u && m.subprograms[info->subprogram].entry;
  out->source = f->allRecords().empty() && !out->describes_calls ? nullptr : f;
  out->has_value_records = needsValueEvents(*f);
  out->is_vararg = abi.is_vararg;
  out->convention = abi.convention;
  if (abi.convention == CallConv::MS)
    for (const Reg r : traits.ms_callee_saved)
      if (!isFP(r) || !m.no_sse)
        kept.push({r, newReg(isFP(r) ? RegClass::VR128 : RegClass::GR64)});
  for (uint32_t a = 0; a != std::min(f->num_args, abi.num_params); ++a)
    if (m.params[abi.first_param + a].is_sret)
      sret_arg = OpId(a);
  for (const ABIPart &p : argsOf(sig))
    if (p.is_byval)
      out->frame_index[OpId(p.value)] = out->frame.push(
          {.size = p.size, .align = uint8_t(p.stack_offset % 16 ? 3 : 4), .is_fixed = true, .offset = p.stack_offset});
  for (OpId op : f->ops(BlockId(0))) {
    const Op &def = (*f)[op];
    if (def.opc != Opcode::Alloca || isDynamicAlloca(op))
      continue;
    uint64_t count = def.numOperands() ? f->constBits(f->operand(op, 0)) : 1;
    uint64_t bytes = m.types[TypeId(def.extra)].size;
    if (count > 1u << 28 || bytes > 1u << 28 || count * bytes > 1u << 28)
      return "alloca size";
    const uint32_t object = frameObject(std::max<uint64_t>(count * bytes, 1), def.flags & AlignMask);
    out->frame[object].rank = rankOfSlot(def);
    out->frame_index[op] = object;
  }
  // Known before the first block is compiled, which is the last one.
  has_freeze = false;
  OwnedVec<OpId> divisions;
  for (BlockId b : rpo) {
    divisions.clear();
    for (OpId op : f->ops(b)) {
      const Op &def = (*f)[op];
      has_freeze |= def.opc == Opcode::Freeze;
      if (isCall(def.opc)) {
        const CallInfo &call = m.calls[def.extra];
        // A stack slot could get another value before the second return.
        if (call.returns_twice)
          return "call that returns twice";
        out->accesses_float_environment |= accessesFloatEnvironment(*f, m, op);
      }
      // A StackSave without a StackRestore is a read of a variable in the stack pointer.
      auto accesses_stack_pointer = [&](Intrinsic kind) {
        return kind == Intrinsic::StackRestore || (kind == Intrinsic::StackSave && f->hasUses(op));
      };
      out->has_dynamic_stack |= def.opc == Opcode::Call
                                    ? accesses_stack_pointer(m.calls[def.extra].kind)
                                    : def.opc == Opcode::Alloca && (b != BlockId(0) || isDynamicAlloca(op));
      // The later one of two divisions of the same numbers takes the other
      // result of the first.
      if (def.opc < Opcode::UDiv || def.opc > Opcode::SRem || isConstant((*f)[f->operand(op, 1)].opc) || isWide(op))
        continue;
      for (OpId d : divisions) {
        Opcode other = (*f)[d].opc;
        if (f->operand(d, 0) == f->operand(op, 0) && f->operand(d, 1) == f->operand(op, 1) && other != def.opc &&
            (other == Opcode::SDiv || other == Opcode::SRem) == (def.opc == Opcode::SDiv || def.opc == Opcode::SRem))
          division_of[op] = d;
      }
      if (division_of[op] == OpId::None)
        divisions.push(op);
    }
  }
  for (uint32_t j = rpo.size(); j-- && !failed();)
    selectBlock(rpo[j]);
  if (!failed())
    finish();
  if (abi_parts.size() == size + sig.num_args + sig.num_results)
    abi_parts.shrink(size);
  // Arguments and results are in registers with a fixed number.
  auto is_vector = [&](const MOperand &x) {
    return x.kind <= MOperand::ImplicitUse && x.index != no_mreg &&
           (x.index >= first_virtual ? out->vregs[x.index - first_virtual] >= RegClass::FR32 : isFP(x.index));
  };
  if (m.no_sse && failure.empty() && std::ranges::any_of(out->operands, is_vector))
    return "-mno-sse with floating-point or vector values";
  return failure;
}

//===----------------------------------------------------------------------===//
// Branches
//===----------------------------------------------------------------------===//

InstructionSelector::Cond InstructionSelector::invert(Cond c) {
  Cond::CombineTy combine = c.combine == Cond::One ? Cond::One : c.combine == Cond::Or ? Cond::And : Cond::Or;
  return {combine, uint8_t(c.cc ^ 1), uint8_t(c.cc2 ^ 1)};
}

// `c` is no conjunction.
InstructionSelector::Cond InstructionSelector::compareForUser(OpId op) {
  const uint32_t user_loc = loc, own_loc = f->attachments[op].loc;
  // For `if (is_positive(x))`, the compare can be all that is left of the inlined call.
  if (own_loc && (*f)[op].block == (*f)[root].block)
    loc = own_loc;
  const Cond c = compare(op);
  loc = user_loc;
  return c;
}

void InstructionSelector::jumpIf(Cond c, uint32_t to) {
  emit(MOpcode::JCC_1, {block(to), imm(c.cc)});
  if (c.combine == Cond::Or)
    emit(MOpcode::JCC_1, {block(to), imm(c.cc2)});
}

InstructionSelector::Logic InstructionSelector::logicOf(OpId v) {
  const Op &def = (*f)[v];
  if (def.opc == Opcode::And || def.opc == Opcode::Or) {
    if (const OpId a = f->operand(v, 0), b = f->operand(v, 1); !isConstant((*f)[b].opc))
      return {a, b, def.opc == Opcode::And};
  } else if (def.opc == Opcode::Select) {
    const OpId a = f->operand(v, 0), x = f->operand(v, 1), y = f->operand(v, 2);
    if (constInt(y) == 0)
      return {a, x, true};
    if (constInt(x) == 1)
      return {a, y, false};
  }
  return {};
}

void InstructionSelector::selectBranch(OpId cond, uint32_t from, Way t, Way e) {
  if (const Logic logic = logicOf(cond);
      logic.a != OpId::None && f->hasOneUse(cond) && (*f)[cond].block == (*f)[root].block) {
    // Two branches. Which one decides is not known.
    Way &decided = logic.is_and ? e : t, &other = logic.is_and ? t : e;
    decided.weight /= 2;
    const Way next{addBlock(), BlockId::None, other.weight + decided.weight};
    selectBranch(logic.a, from, logic.is_and ? next : t, logic.is_and ? e : next);
    endBlock();
    startBlock(next.block);
    return selectBranch(logic.b, next.block, t, e);
  }
  Cond c = condition(cond);
  if (c.combine == Cond::And) {
    c = invert(c);
    std::swap(t, e);
  }
  jumpIf(c, t.block);
  jump(e.block);
  for (const Way &way : {t, e})
    if (way.to == BlockId::None)
      addSucc(from, way.block, way.weight);
    else
      addEdge(from, way.to, way.weight);
}

void InstructionSelector::selectSwitch(OpId op) {
  BlockId b = (*f)[op].block, other = f->succs(b)[0];
  OpId cond = f->operand(op, 0);
  PartTy ty = scalarTy(cond);
  if (failed())
    return;
  bool is64 = ty.is64();
  std::span<const uint32_t> w = weights.weights.slice(weights.first[b], f->numSuccs(b));
  uint32_t other_weight = w[0];
  // No value gets there.
  bool is_dead = (*f)[firstNonPhi(*f, other)].opc == Opcode::Unreachable;

  // Values from lo to hi that go to one block, or a table or bit tests.
  struct Cluster {
    enum KindTy : uint8_t { Range, Table, Bits } kind;
    int64_t lo, hi;
    BlockId to;
    uint32_t weight, first, count;
  };
  OwnedVec<Cluster> ranges, clusters;
  for (uint32_t i = 1; i != (*f)[op].numOperands(); ++i) {
    int64_t v = signExtend(f->constBits(f->operand(op, i)), ty.bits);
    ranges.push({Cluster::Range, v, v, f->succs(b)[i], w[i], 0, 0});
  }
  std::sort(ranges.begin(), ranges.end(), [](const Cluster &x, const Cluster &y) { return x.lo < y.lo; });
  uint32_t num_ranges = 0;
  for (const Cluster &x : ranges)
    if (num_ranges && ranges[num_ranges - 1].to == x.to && ranges[num_ranges - 1].hi + 1 == x.lo)
      ranges[num_ranges - 1].hi = x.hi, ranges[num_ranges - 1].weight += x.weight;
    else
      ranges[num_ranges++] = x;
  ranges.shrink(num_ranges);

  // The number of values in the ranges before each.
  OwnedVec<uint64_t> num_values;
  num_values.push(0);
  for (const Cluster &x : ranges)
    num_values.push(num_values.back() + (x.hi - x.lo + 1));
  auto span_of = [&](uint32_t first, uint32_t last) { return uint64_t(ranges[last].hi) - uint64_t(ranges[first].lo); };
  // At least 4 entries, of which a tenth is not the default.
  auto fits_table = [&](uint32_t first, uint32_t last) {
    uint64_t used = num_values[last + 1] - num_values[first], span = span_of(first, last);
    return !info->no_jump_tables && last - first >= 3 && span < 1 << 24 && used * 10 >= span + 1;
  };
  auto fits_bits = [&](uint32_t first, uint32_t last) {
    if (span_of(first, last) >= 64)
      return false;
    BlockId targets[3];
    unsigned num_targets = 0, compares = 0;
    for (uint32_t i = first; i <= last; ++i) {
      compares += ranges[i].lo == ranges[i].hi ? 1 : 2;
      if (std::find(targets, targets + num_targets, ranges[i].to) != targets + num_targets)
        continue;
      if (num_targets == 3)
        return false;
      targets[num_targets++] = ranges[i].to;
    }
    return compares >= (num_targets == 1 ? 3u : num_targets == 2 ? 5u : 6u);
  };
  for (uint32_t first = 0; first != ranges.size();) {
    uint32_t last = first;
    Cluster x = ranges[first];
    for (uint32_t i = ranges.size(); --i > first && last == first;)
      if (fits_bits(first, i))
        x.kind = Cluster::Bits, last = i;
      else if (fits_table(first, i))
        x.kind = Cluster::Table, last = i;
      else if (i - first > 512)
        i = first + 512;
    x.hi = ranges[last].hi, x.first = first, x.count = last - first + 1;
    for (uint32_t i = first + 1; i <= last; ++i)
      x.weight += ranges[i].weight;
    clusters.push(x);
    first = last + 1;
  }

  MReg value = extend(cond, /*is_signed=*/true, is64 ? 64 : 32);
  uint32_t current = block_of[b];
  auto go_on = [&](uint32_t next) {
    endBlock();
    startBlock(next);
    current = next;
  };
  auto edge = [&](uint32_t next, uint32_t weight) { addSucc(current, next, weight); };

  // Compiles clusters first to last, for values that are known to be in lo to hi,
  // at the end of the current block.
  auto lower = [&](auto &self, uint32_t first, uint32_t last, int64_t lo, int64_t hi, uint32_t default_weight) -> void {
    if (failed())
      return;
    uint32_t total = default_weight;
    for (uint32_t i = first; i <= last; ++i)
      total += clusters[i].weight;
    if (last - first >= 3) {
      uint32_t mid = first + (last - first + 1) / 2, left = addBlock(), right = addBlock();
      uint32_t left_weight = default_weight / 2;
      for (uint32_t i = first; i != mid; ++i)
        left_weight += clusters[i].weight;
      int64_t pivot = clusters[mid].lo;
      jumpIf(compareInt(value, pivot, is64, Pred::SLT), left);
      jump(right);
      edge(left, left_weight), edge(right, total - left_weight);
      go_on(left);
      self(self, first, mid - 1, lo, pivot - 1, default_weight / 2);
      go_on(right);
      return self(self, mid, last, pivot, hi, default_weight / 2);
    }
    for (uint32_t i = first; i <= last; ++i) {
      const Cluster x = clusters[i];
      total -= x.weight;
      bool is_last = i == last;
      // What is left can only be in x.
      bool is_certain = is_last && (is_dead || (x.lo <= lo && x.hi >= hi));
      uint32_t next = is_last ? block_of[other] : addBlock();
      if (x.kind == Cluster::Range) {
        if (!is_certain) {
          Cond c = x.lo == x.hi ? compareInt(value, x.lo, is64, Pred::EQ)
                   : x.lo <= lo ? compareInt(value, x.hi, is64, Pred::SLE)
                   : x.hi >= hi ? compareInt(value, x.lo, is64, Pred::SGE)
                                : compareInt(subtractInt(value, x.lo, is64), x.hi - x.lo, is64, Pred::ULE);
          jumpIf(c, block_of[x.to]);
          jump(next);
          is_last ? addEdge(current, other, total) : edge(next, total);
        } else {
          jump(block_of[x.to]);
        }
        addEdge(current, x.to, x.weight);
      } else {
        MReg index = subtractInt(value, x.lo, is64);
        uint32_t body = current;
        // The edge to the default from the table or bit tests.
        uint32_t rest = x.kind == Cluster::Table && !is_certain ? total / 2 : 0;
        if (!is_certain) {
          // To the default, or to the next compare.
          Cond c = compareInt(index, x.hi - x.lo, is64, Pred::UGT);
          body = addBlock();
          jumpIf(c, next);
          is_last ? addEdge(current, other, total - rest) : edge(next, total - rest);
          jump(body);
          edge(body, x.weight + rest);
          go_on(body);
        }
        if (x.kind == Cluster::Bits) {
          bool wide_bits = x.hi - x.lo >= 32;
          MReg bit = wide_bits == is64 ? index : is64 ? newReg(RegClass::GR32) : zeroExtend32(index);
          if (!wide_bits && is64)
            emit(MOpcode::COPY, {definition(bit), use(index, SubReg::Low32)});
          uint32_t weight = x.weight;
          for (uint32_t j = x.first; j != x.first + x.count; ++j) {
            BlockId to = ranges[j].to;
            bool is_known = false;
            uint64_t mask = 0;
            uint32_t to_weight = 0;
            for (uint32_t k = x.first; k != x.first + x.count; ++k) {
              if (ranges[k].to != to)
                continue;
              is_known |= k < j;
              to_weight += ranges[k].weight;
              for (int64_t v = ranges[k].lo; v <= ranges[k].hi; ++v)
                mask |= uint64_t(1) << (v - x.lo);
            }
            if (is_known)
              continue;
            weight -= to_weight;
            Cond c = testBit(mask, bit, wide_bits);
            uint32_t after = addBlock();
            jumpIf(c, block_of[to]);
            jump(after);
            addEdge(current, to, to_weight);
            edge(after, std::max(weight, 1u));
            go_on(after);
          }
          jump(next);
          is_last ? addEdge(current, other, 1) : edge(next, 1);
        } else {
          // Between two clusters, what the table does not have goes to the next.
          uint32_t table = out->jump_tables.push({out->table_blocks.size(), uint32_t(x.hi - x.lo + 1)});
          bool has_hole = false;
          int64_t v = x.lo;
          for (uint32_t j = x.first; j != x.first + x.count; ++j) {
            for (; v != ranges[j].lo; ++v)
              out->table_blocks.push(next), has_hole = true;
            for (; v <= ranges[j].hi; ++v)
              out->table_blocks.push(block_of[ranges[j].to]);
          }
          jumpToTable(table, is64 ? index : zeroExtend32(index));
          for (uint32_t j = x.first; j != x.first + x.count; ++j)
            addEdge(current, ranges[j].to, ranges[j].weight);
          if (has_hole)
            is_last ? addEdge(current, other, std::max(rest, 1u)) : edge(next, std::max(rest, 1u));
        }
      }
      if (is_last)
        return;
      if (x.kind == Cluster::Range && x.lo <= lo)
        lo = x.hi + 1;
      go_on(next);
    }
  };
  int64_t max = signExtend((uint64_t(1) << (ty.bits - 1)) - 1, 64);
  if (clusters.empty()) {
    jump(block_of[other]);
    return addEdge(current, other, 1);
  }
  lower(lower, 0, clusters.size() - 1, -max - 1, max, is_dead ? 0 : other_weight);
}

uint32_t InstructionSelector::padFor(BlockId unwind) {
  if (pad_index[unwind] != ~0u)
    return pad_index[unwind];
  const char *error = nullptr;
  uint32_t n = out->addLandingPad(*f, m, firstNonPhi(*f, unwind), error);
  if (error)
    fail(error);
  out->blocks[block_of[unwind]].pad = n;
  return pad_index[unwind] = n;
}

void InstructionSelector::selectTerminator(OpId op) {
  const Op &def = (*f)[op];
  uint32_t number = block_of[def.block];
  std::span<const BlockId> succs = f->succs(def.block);
  std::span<const uint32_t> w = weights.weights.slice(weights.first[def.block], succs.size());
  switch (def.opc) {
  case Opcode::Br:
    jump(block_of[succs[0]]);
    return addEdge(number, succs[0], 1);
  case Opcode::CondBr: {
    std::optional<uint64_t> c = constInt(f->operand(op, 0));
    if (c || succs[0] == succs[1]) {
      BlockId to = succs[c && !*c];
      jump(block_of[to]);
      return addEdge(number, to, 1);
    }
    return selectBranch(f->operand(op, 0), number, {block_of[succs[0]], succs[0], w[0]},
                        {block_of[succs[1]], succs[1], w[1]});
  }
  case Opcode::Switch:
    return selectSwitch(op);
  case Opcode::Invoke:
    selectCall(op);
    if (failed())
      return;
    jump(block_of[succs[0]]);
    addEdge(number, succs[0], w[0]);
    return addEdge(number, succs[1], w[1]);
  case Opcode::Ret:
    return selectReturn(op);
  case Opcode::Resume:
    return selectResume(reg(f->operand(op, 0)));
  case Opcode::Unreachable:
    return;
  default:
    return fail(getName(def.opc));
  }
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

void InstructionSelector::callLibrary(std::string_view name, std::span<const OpId> args, OpId op, TypeId result) {
  arg_types.clear();
  for (OpId v : args)
    arg_types.push((*f)[v].type);
  uint32_t size = abi_parts.size();
  lowerCall(computeSignature(result, {}), args, OpId::None, librarySymbol(name), op, /*is_vararg=*/false, ~0u,
            /*is_tail=*/false);
  abi_parts.shrink(size);
}

void InstructionSelector::callMath(std::string_view name, std::span<const OpId> args, OpId op) {
  std::string_view function = mathFunction(name, scalarTy(args[0]).size == 4 ? 'f' : 0);
  if (failed())
    return;
  if (function.empty())
    return fail("library function");
  callLibrary(function, args, op, (*f)[op].type);
}

void InstructionSelector::selectCall(OpId op) {
  const Op &def = (*f)[op];
  const CallInfo call = m.calls[def.extra];
  OperandRange operands = f->operands(op);
  std::span<const OpId> args = operands.first(operands.size() - 1);
  if (call.kind != Intrinsic::None && !isLibraryFunction(call.kind)) {
    if (def.opc == Opcode::Invoke)
      return fail("invoke of an intrinsic");
    return selectIntrinsic(op, call, args);
  }
  const bool is_tail = def.block == (*f)[root].block && root != op;
  if (call.must_tail && !is_tail)
    return fail("tail call");
  arg_types.clear();
  for (OpId v : args)
    arg_types.push((*f)[v].type);
  const ABIInfo &abi = m.abis[call.abi];
  uint32_t size = abi_parts.size();
  Signature s = computeCallSignature(def.type, call);
  uint32_t pad = def.opc == Opcode::Invoke ? padFor(f->succs(def.block)[1]) : ~0u;
  lowerCall(s, args, operands.back(), 0, op, abi.is_vararg, pad, is_tail);
  abi_parts.shrink(size);
}

// Whether `call` can be a jump in place of the return `ret`.
bool InstructionSelector::isTailCall(OpId op, OpId ret) {
  const Op &def = (*f)[op];
  if (def.opc != Opcode::Call || out->is_vararg || out->has_dynamic_stack)
    return false;
  const CallInfo &call = m.calls[def.extra];
  if ((info->no_tail_calls || call.no_tail) && !call.must_tail)
    return false;
  if (call.kind != Intrinsic::None && !isLibraryFunction(call.kind))
    return false;
  // Without objects in the frame, nothing can point into it.
  if (!out->frame.empty() && !(def.flags & Tail) && !call.must_tail)
    return false;
  const ABIInfo &abi = m.abis[call.abi], &own = m.abis[info->abi];
  // The callee may not change registers that this function has to keep.
  if (abi.result != own.result || abi.unsupported ||
      (abi.convention != own.convention && own.convention != CallConv::PreserveNone))
    return false;
  // A result in memory goes where the caller of this function wants its own.
  OpId sret = OpId::None;
  for (uint32_t i = 0; i != abi.num_params; ++i) {
    const ParamInfo &p = m.params[abi.first_param + i];
    if (p.is_byval)
      return false;
    if (p.is_sret)
      sret = opOf(f->operand(op, i));
  }
  if (sret != sret_arg)
    return false;
  if ((*f)[ret].numOperands()) {
    OpId v = f->operand(ret, 0);
    const ValueTy &ty = typeOf(v);
    if (ty.in_memory || typeOf(op).in_memory || typeOf(op).num_parts != ty.num_parts)
      return false;
    for (unsigned p = 0; p != ty.num_parts; ++p) {
      Part x = resolve(v, p);
      if (x.v != op || x.part != p || classOf(typeOf(op).parts[p]) != classOf(ty.parts[p]))
        return false;
    }
  }
  arg_types.clear();
  OperandRange operands = f->operands(op);
  for (OpId v : operands.first(operands.size() - 1))
    arg_types.push((*f)[v].type);
  uint32_t size = abi_parts.size();
  Signature s = computeCallSignature(def.type, call);
  bool fits = !s.unsupported && !s.stack_size;
  // The address must be in a register that the epilogue does not restore.
  unsigned num_gp = 0;
  for (const ABIPart &p : argsOf(s))
    num_gp += p.reg != NoReg && !p.ty.is_fp && !(traits.callee_saved >> p.reg & 1);
  OpId callee = opOf(operands.back());
  fits &= (*f)[callee].opc == Opcode::ConstSymbol || num_gp <= traits.max_tail_call_args;
  abi_parts.shrink(size);
  return fits;
}

void InstructionSelector::selectReturn(OpId op) {
  // Ops that only name a part of the result can be between a call and the return.
  OpId call = f->prev(op);
  auto is_name = [&](OpId v) {
    const Op &def = (*f)[v];
    if (def.opc == Opcode::Call)
      return m.calls[def.extra].kind == Intrinsic::LifetimeEnd;
    return def.opc != Opcode::Phi && isRemovable(m, def) && resolve(v).v != v;
  };
  while (call != OpId::None && is_name(call))
    call = f->prev(call);
  if (call != OpId::None && isTailCall(call, op)) {
    is_done[call] = true;
    return selectCall(call);
  }
  OwnedVec<MOperand> operands;
  operands.push(imm(0));
  OwnedVec<Copy> copies;
  copies.append({kept.begin(), kept.size()});
  if ((*f)[op].numOperands()) {
    OpId v = f->operand(op, 0);
    for (const ABIPart &p : resultsOf(sig)) {
      if (p.is_x87 || p.in_memory)
        return fail("result in memory");
      bool extends = p.extension != Extension::None && p.ty.bits < 32 && !p.ty.is_fp;
      copies.push({p.reg, extends ? extend(v, p.extension == Extension::Sign, 32) : reg(v, p.part)});
    }
  } else if (sret_arg != OpId::None && traits.sret_result != NoReg) {
    copies.push({traits.sret_result, reg(sret_arg)});
  }
  for (Copy x : copies) {
    emit(MOpcode::COPY, {definition(x.to), use(x.from)});
    operands.push(use(x.to, subOf(classOf(x.from))));
  }
  emit(MOpcode::RET, operands);
}

void InstructionSelector::selectLandingPad(OpId op) {
  const ValueTy &ty = typeOf(op);
  if (ty.num_parts != 2 || ty.in_memory || ty.parts[0].is_fp || ty.parts[1].is_fp)
    return fail("landing pad type");
  MReg regs[2];
  for (unsigned p = 0; p != 2; ++p)
    copy(regs[p] = newReg(RegClass::GR64), use(p ? traits.selector : traits.exception));
  for (unsigned p = 0; p != 2; ++p)
    if (regOf(op, p))
      copy(result(op, p), low(regs[p], ty.parts[p].is64() ? 8 : 4));
}

void InstructionSelector::selectResume(MReg exception) {
  emit(MOpcode::ADJCALLSTACKDOWN64, {imm(0), imm(0), imm(0)});
  emit(MOpcode::COPY, {definition(traits.first_arg), use(exception)});
  emit(traits.call,
       {symbol(librarySymbol("_Unwind_Resume")), {.kind = MOperand::ImplicitUse, .index = traits.first_arg}});
  emit(MOpcode::ADJCALLSTACKUP64, {imm(0), imm(0)});
  out->has_calls = true;
}

//===----------------------------------------------------------------------===//
// Vectors of 128 bits
//===----------------------------------------------------------------------===//

unsigned InstructionSelector::elementSize(OpId v) const {
  const TypeInfo &type = m.types[(*f)[v].type];
  return type.kind == TypeKind::Vector ? m.types[type.element].size : 0;
}

bool InstructionSelector::isFloatVector(OpId v) const {
  return m.types[m.types[(*f)[v].type].element].kind == TypeKind::Float;
}

std::optional<InstructionSelector::Bits128> InstructionSelector::vectorConstant(OpId v, unsigned part) {
  while ((*f)[v].opc == Opcode::BitCast)
    v = f->operand(v, 0);
  const Op &def = (*f)[v];
  const ValueTy &ty = typeOf(v);
  if (part >= ty.num_parts || ty.parts[part].bits != 128)
    return std::nullopt;
  switch (def.opc) {
  case Opcode::ConstNull:
    return Bits128{0, 0};
  case Opcode::ConstSplat: {
    uint64_t bits = f->constBits(v);
    for (unsigned n = 8 * elementSize(v); n < 64; n *= 2)
      bits |= bits << n;
    return Bits128{bits, bits};
  }
  case Opcode::ConstOpaque: {
    const SymbolInfo &s = m.symbols[def.extra];
    if (!s.data || s.num_relocs)
      return std::nullopt;
    Bits128 bits;
    memcpy(&bits, s.data + ty.offsets[part], 16);
    return bits;
  }
  // Two halves.
  case Opcode::InsertElement: {
    const OpId low = f->operand(v, 0);
    if (elementSize(v) != 8 || (*f)[low].opc != Opcode::InsertElement || constInt(f->operand(v, 2)) != 1 ||
        constInt(f->operand(low, 2)) != 0)
      return std::nullopt;
    const std::optional<uint64_t> lo = constInt(f->operand(low, 1)), hi = constInt(f->operand(v, 1));
    return lo && hi ? std::optional(Bits128{*lo, *hi}) : std::nullopt;
  }
  default:
    return std::nullopt;
  }
}

std::optional<uint64_t> InstructionSelector::splatInt(OpId v) const {
  const Op &def = (*f)[v];
  return def.opc == Opcode::ConstSplat  ? std::optional(f->constBits(v))
         : def.opc == Opcode::ConstNull ? std::optional(uint64_t(0))
                                        : std::nullopt;
}

OpId InstructionSelector::splatScalar(OpId v) const {
  if ((*f)[v].opc != Opcode::ShuffleVector)
    return OpId::None;
  for (uint32_t i : f->words(v))
    if (i)
      return OpId::None;
  const OpId from = f->operand(v, 0);
  const bool inserts = (*f)[from].opc == Opcode::InsertElement && (*f)[f->operand(from, 2)].opc == Opcode::ConstInt &&
                       !f->constBits(f->operand(from, 2));
  return inserts ? f->operand(from, 1) : OpId::None;
}

bool InstructionSelector::isEvenElements(OpId v) const {
  const std::span<const uint32_t> mask = f->words(v);
  for (uint32_t i = 0; i != mask.size(); ++i)
    if (mask[i] != 2 * i)
      return false;
  return true;
}
} // namespace lamvil
