//===- OwnFolds.cpp - What miniopt's InstCombine and Simplify do not have -===//
#include "Passes/OwnPasses.h"
#include "Passes/Simplify.h"
#include <bit>
#include <cmath>

namespace lamvil {
std::span<const uint8_t> constantData(const Func &f, const ModuleInfo &m, OpId ptr) {
  if (f[ptr].opc != Opcode::ConstSymbol)
    return {};
  const SymbolInfo &symbol = m.symbols[f[ptr].extra];
  uint64_t offset = f.symbolOffset(ptr);
  if (!symbol.data || offset >= symbol.size)
    return {};
  uint64_t end = symbol.size;
  for (const DataReloc &r : m.data_relocs.slice(symbol.first_reloc, symbol.num_relocs))
    if (r.offset + 8 > offset)
      end = std::min<uint64_t>(end, r.offset);
  return {symbol.data + offset, end > offset ? end - offset : 0};
}

std::optional<uint64_t> stringLength(const Func &f, const ModuleInfo &m, OpId ptr) {
  const std::span<const uint8_t> data = constantData(f, m, ptr);
  const auto nul = std::find(data.begin(), data.end(), 0);
  return nul == data.end() ? std::nullopt : std::optional<uint64_t>(nul - data.begin());
}

bool isTestedForZero(const Func &f, OpId v) {
  for (UseRef u : f.uses(v)) {
    if (f[u.user].opc != Opcode::ICmp || u.n)
      return false;
    const OpId other = f.operand(u.user, 1);
    if (const Pred p = getPred(f[u.user]); p != Pred::EQ && p != Pred::NE)
      return false;
    if (f[other].opc != Opcode::ConstInt || f.constBits(other))
      return false;
  }
  return true;
}

OpId swapBytes(Func &f, ModuleInfo &m, OpId before, OpId v) {
  const TypeId type = f[v].type;
  // An intrinsic has no callee.
  const OpId poison = f.getConst(Opcode::ConstPoison, type, 0), eight = f.getConst(Opcode::ConstInt, type, 8);
  CallInfo info;
  info.kind = m.types[type].bits == 16 ? Intrinsic::Fshl : Intrinsic::Bswap;
  info.reads = info.writes = info.writes_hidden = info.may_not_return = info.may_unwind = info.may_free = false;
  info.speculatable = info.is_intrinsic = true;
  const uint32_t call = m.getCreatedCall(info);
  const OpId rotated[] = {v, v, eight, poison}, swapped[] = {v, poison};
  const OpId op =
      f.create(Opcode::Call, type, 0,
               info.kind == Intrinsic::Fshl ? std::span<const OpId>(rotated) : std::span<const OpId>(swapped), call);
  f.attachments[op].loc = f.attachments[before].loc;
  f.insertBefore(before, op);
  return op;
}

// How many bytes `size` has from `offset` on.
static uint64_t rest(uint64_t size, int64_t offset) {
  return offset < 0 || uint64_t(offset) > size ? 0 : size - offset;
}

bool hasObjectSize(const ModuleInfo &m, uint32_t symbol, bool is_least) {
  // The definition that the linker takes can be larger, if it is not this one.
  const SymbolInfo &s = m.symbols[symbol];
  const bool is_exact = s.linkage == Linkage::External || s.linkage >= Linkage::Internal;
  return s.is_object && s.function == ~0u && s.linkage != Linkage::UndefinedWeak && (is_exact || is_least);
}

OpId returnedArgument(const Func &f, const ModuleInfo &m, OpId call) {
  const Op &callee = f[f.operands(call).back()];
  if (callee.opc != Opcode::ConstSymbol || f[call].numOperands() < 2)
    return OpId::None;
  const SymbolInfo &symbol = m.symbols[callee.extra];
  if (symbol.function != ~0u || symbol.is_not_library)
    return OpId::None;
  std::string_view name = symbol.name;
  name.remove_prefix(m.target.isMacOS() && name.starts_with('_'));
  if (name.starts_with("__") && name.ends_with("_chk"))
    name = name.substr(2, name.size() - 6);
  static constexpr std::string_view names[] = {"memcpy", "memmove", "memset", "strcat", "strcpy", "strncat", "strncpy"};
  return std::ranges::find(names, name) != std::end(names) ? f.operand(call, 0) : OpId::None;
}

std::optional<Allocation> allocationOf(const Func &f, const ModuleInfo &m, OpId call) {
  const Op &callee = f[f.operands(call).back()];
  if (callee.opc != Opcode::ConstSymbol)
    return std::nullopt;
  // The operands, + 1.
  const SymbolInfo &symbol = m.symbols[callee.extra];
  uint32_t size_at = symbol.alloc_size, count_at = symbol.alloc_count;
  static constexpr struct {
    std::string_view name;
    uint8_t size, count;
  } allocators[] = {{"malloc", 0, 0},        {"calloc", 0, 1}, {"realloc", 1, 1}, {"reallocarray", 1, 2},
                    {"aligned_alloc", 1, 1}, {"_Znwm", 0, 0},  {"_Znam", 0, 0}};
  if (!size_at) {
    std::string_view name = symbol.name;
    name.remove_prefix(m.target.isMacOS() && name.starts_with('_'));
    const auto a = std::ranges::find(allocators, name, &std::remove_cvref_t<decltype(allocators[0])>::name);
    if (a == std::end(allocators) || symbol.function != ~0u || symbol.is_not_library)
      return std::nullopt;
    size_at = a->size + 1, count_at = a->count != a->size ? a->count + 1 : 0;
  }
  // The callee is the last operand.
  if (f[call].numOperands() <= std::max(size_at, count_at))
    return std::nullopt;
  return Allocation{f.operand(call, size_at - 1), count_at ? f.operand(call, count_at - 1) : OpId::None};
}

// The size of the memory from `offset` behind `ptr` on, to the end of the object. The least or largest possible one.
static std::optional<uint64_t> objectSize(const Func &f, const ModuleInfo &m, OpId ptr, int64_t offset, bool is_least,
                                          unsigned depth) {
  const Op &def = f[ptr];
  auto constant = [&](OpId v) -> std::optional<uint64_t> {
    return f[v].opc == Opcode::ConstInt ? std::optional(f.constBits(v)) : std::nullopt;
  };
  if (!depth)
    return std::nullopt;
  switch (def.opc) {
  case Opcode::Alloca: {
    const std::optional<uint64_t> count = def.numOperands() ? constant(f.operand(ptr, 0)) : 1;
    return count ? std::optional(rest(*count * m.types[TypeId(def.extra)].size, offset)) : std::nullopt;
  }
  case Opcode::ConstSymbol:
    if (!hasObjectSize(m, def.extra, is_least))
      return std::nullopt;
    return rest(m.symbols[def.extra].size, f.symbolOffset(ptr) + offset);
  case Opcode::GEP:
    if (const auto index = constant(f.operand(ptr, 1)))
      return objectSize(f, m, f.operand(ptr, 0), offset + int64_t(*index) * def.extra, is_least, depth - 1);
    return std::nullopt;
  case Opcode::Select:
  case Opcode::Phi: {
    std::optional<uint64_t> size;
    for (uint32_t i = def.opc == Opcode::Select; i != def.numOperands(); ++i) {
      const auto one = objectSize(f, m, f.operand(ptr, i), offset, is_least, depth - 1);
      if (!one)
        return std::nullopt;
      size = !size ? *one : is_least ? std::min(*size, *one) : std::max(*size, *one);
    }
    return size;
  }
  case Opcode::Call:
  case Opcode::Invoke: {
    if (const OpId same = returnedArgument(f, m, ptr); same != OpId::None)
      return objectSize(f, m, same, offset, is_least, depth - 1);
    const std::optional<Allocation> a = allocationOf(f, m, ptr);
    if (!a)
      return std::nullopt;
    const std::optional<uint64_t> size = constant(a->size), count = a->count != OpId::None ? constant(a->count) : 1;
    uint64_t product;
    if (!size || !count || __builtin_mul_overflow(*size, *count, &product) || int64_t(product) < 0)
      return std::nullopt;
    return rest(product, offset);
  }
  default:
    return std::nullopt;
  }
}

OpId simplifyMore(Func &f, const ModuleInfo &m, OpId op) {
  const Op &def = f[op];
  const OpId x = def.numOperands() ? f.operand(op, 0) : OpId::None;
  const TypeInfo &to = m.types[def.type];
  auto get_float = [&] {
    const uint64_t bits = f.constBits(x);
    return m.types[f[x].type].bits == 32 ? std::bit_cast<float>(uint32_t(bits)) : std::bit_cast<double>(bits);
  };
  switch (def.opc) {
  case Opcode::BitCast:
    return f[x].opc == Opcode::BitCast && f[f.operand(x, 0)].type == def.type ? f.operand(x, 0) : OpId::None;
  case Opcode::FPTrunc:
    return f[x].opc == Opcode::FPExt && f[f.operand(x, 0)].type == def.type ? f.operand(x, 0) : OpId::None;
  case Opcode::FPToSI:
  case Opcode::FPToUI:
    if (f[x].opc == Opcode::ConstFP && to.kind == TypeKind::Int) {
      // Other values than those of the type give poison.
      const bool is_signed = def.opc == Opcode::FPToSI;
      const double c = std::trunc(get_float()), limit = std::ldexp(1.0, to.bits - is_signed);
      if (c < limit && c >= (is_signed ? -limit : 0))
        return f.getConst(Opcode::ConstInt, def.type,
                          (is_signed ? uint64_t(int64_t(c)) : uint64_t(c)) & lowBits(to.bits));
    }
    return OpId::None;
  case Opcode::FNeg:
    if (f[x].opc == Opcode::FNeg)
      return f.operand(x, 0);
    if (f[x].opc != Opcode::ConstFP)
      return OpId::None;
    return f.getConst(Opcode::ConstFP, def.type, f.constBits(x) ^ 1ull << (to.bits - 1));
  case Opcode::Load:
    if (to.kind == TypeKind::Ptr && f[x].opc == Opcode::ConstSymbol && m.symbols[f[x].extra].data &&
        !(def.flags & Volatile)) {
      const SymbolInfo &symbol = m.symbols[f[x].extra];
      for (const DataReloc &r : m.data_relocs.slice(symbol.first_reloc, symbol.num_relocs))
        if (int64_t(r.offset) == f.symbolOffset(x) && int32_t(r.addend) == r.addend)
          return f.getConst(Opcode::ConstSymbol, def.type, uint64_t(r.symbol) << 32 | uint32_t(r.addend));
    }
    return OpId::None;
  case Opcode::Call:
    if (m.calls[def.extra].kind == Intrinsic::ObjectSize)
      if (const auto size = objectSize(f, m, x, 0, f.constBits(f.operand(op, 1)), 8))
        return f.getConst(Opcode::ConstInt, def.type, *size);
    return OpId::None;
  default:
    return OpId::None;
  }
}

// A value from which `v` is computed that has the same bits in `mask`.
OpId InstCombine::skipUnread(const Func &f, OpId v, uint64_t mask) const {
  while (true) {
    const Op &def = f[v];
    if (def.opc == Opcode::ZExt || def.opc == Opcode::SExt) {
      OpId x = f.operand(v, 0);
      if (f[x].opc != Opcode::Trunc || f[f.operand(x, 0)].type != def.type || mask & ~lowBits(width(f, x)))
        return v;
      v = f.operand(x, 0);
      continue;
    }
    if (def.opc == Opcode::And) {
      if (f[f.operand(v, 1)].opc != Opcode::ConstInt || mask & ~f.constBits(f.operand(v, 1)))
        return v;
      v = f.operand(v, 0);
      continue;
    }
    if (def.opc != Opcode::Or && def.opc != Opcode::Xor && def.opc != Opcode::Add)
      return v;
    // The lower bits of a sum carry into those in `mask`.
    const uint64_t read = def.opc == Opcode::Add ? lowBits(std::bit_width(mask)) : mask;
    auto is_unread = [&](uint32_t i) { return !(possibleBits(f, m, f.operand(v, i), max_depth - 1) & read); };
    if (is_unread(1))
      v = f.operand(v, 0);
    else if (is_unread(0))
      v = f.operand(v, 1);
    else
      return v;
  }
}

// Of the result of `op`, only the bits in `mask` are read. Removes ops before
// it that only change others.
bool InstCombine::dropUnread(Func &f, OpId op, uint64_t mask, unsigned depth) {
  const Op def = f[op];
  if (depth == 4 || !isInt(def.type) || width(f, op) > 64)
    return false;
  uint64_t all = lowBits(width(f, op)), c = 0;
  mask &= all;
  uint64_t masks[3] = {mask, mask, mask};
  bool has_const = def.numOperands() == 2 && f[f.operand(op, 1)].opc == Opcode::ConstInt;
  if (has_const)
    c = f.constBits(f.operand(op, 1));
  switch (def.opc) {
  case Opcode::And:
    if (has_const)
      masks[0] &= c;
    break;
  case Opcode::Or:
    masks[0] &= ~c;
    break;
  case Opcode::Xor:
  case Opcode::Trunc:
    break;
  case Opcode::Select:
    masks[0] = 1;
    break;
  case Opcode::Add:
  case Opcode::Sub:
  case Opcode::Mul:
    masks[0] = masks[1] = lowBits(std::bit_width(mask));
    break;
  case Opcode::Shl:
  case Opcode::LShr:
  case Opcode::AShr:
    if (!has_const || c >= width(f, op))
      return false;
    masks[0] = def.opc == Opcode::Shl ? mask >> c : mask << c & all;
    // The sign fills the upper bits.
    if (def.opc == Opcode::AShr && mask & ~(all >> c))
      masks[0] |= all & ~(all >> 1);
    break;
  case Opcode::ZExt:
  case Opcode::SExt: {
    uint64_t small = lowBits(width(f, f.operand(op, 0)));
    masks[0] = mask & small;
    if (def.opc == Opcode::SExt && mask & ~small)
      masks[0] |= small & ~(small >> 1);
    break;
  }
  default:
    return false;
  }
  bool changed = false;
  for (uint32_t i = 0; i != def.numOperands(); ++i) {
    OpId v = f.operand(op, i);
    if (isConstant(f[v].opc) || !isInt(f[v].type) || width(f, v) > 64)
      continue;
    if (OpId x = skipUnread(f, v, masks[i]); x != v) {
      f.setOperand(op, i, x);
      eraseIfDead(f, v);
      changed = true, v = x;
    }
    if (f.hasOneUse(v))
      changed |= dropUnread(f, v, masks[i], depth + 1);
  }
  // What they say about the other bits may no longer hold.
  if (changed)
    f[op].flags = 0;
  if (changed && depth) {
    // Nor what records say about variables.
    f.changeRecordsOf(op, [](uint32_t) { return OpId::None; });
    // An operand may fold with its new operands: (X >> C) >> C.
    visit(f, op);
  }
  return changed;
}

// Whether the bytes of `v` in `mask`, moved up by `by` bits, are bytes that
// swapping all bytes of `x` puts there. `found`: the bytes that others give.
bool InstCombine::givesSwappedBytes(const Func &f, OpId v, uint64_t mask, int by, OpId &x, uint32_t &found,
                                    unsigned depth) const {
  if (!mask)
    return true;
  if (depth == 10)
    return false;
  const Opcode opc = f[v].opc;
  if (opc == Opcode::Or)
    return givesSwappedBytes(f, f.operand(v, 0), mask, by, x, found, depth + 1) &&
           givesSwappedBytes(f, f.operand(v, 1), mask, by, x, found, depth + 1);
  const int bits = width(f, v);
  if ((opc == Opcode::And || opc == Opcode::Shl || opc == Opcode::LShr) && f[f.operand(v, 1)].opc == Opcode::ConstInt) {
    const uint64_t c = f.constBits(f.operand(v, 1));
    if (opc != Opcode::And && c >= uint64_t(bits))
      return false;
    mask = opc == Opcode::And ? mask & c : opc == Opcode::Shl ? mask >> c : mask << c & lowBits(bits);
    by += opc == Opcode::And ? 0 : opc == Opcode::Shl ? int(c) : -int(c);
    return givesSwappedBytes(f, f.operand(v, 0), mask, by, x, found, depth + 1);
  }
  if (x == OpId::None)
    x = v;
  if (x != v)
    return false;
  for (int i = 0; i != bits; i += 8) {
    const uint64_t byte = mask >> i & 0xff;
    if (!byte)
      continue;
    if (byte != 0xff || i + by != bits - 8 - i || found >> i / 8 & 1)
      return false;
    found |= 1u << i / 8;
  }
  return true;
}

bool InstCombine::foldByteSwap(Func &f, OpId op) {
  const TypeId type = f[op].type;
  const unsigned bits = m.types[type].kind == TypeKind::Int ? m.types[type].bits : 0;
  OpId x = OpId::None;
  uint32_t found = 0;
  if ((bits != 32 && bits != 64) || !givesSwappedBytes(f, op, lowBits(bits), 0, x, found, 0) ||
      found != lowBits(bits / 8))
    return false;
  return replace(f, op, ByteSwap, swapBytes(f, m, op, x));
}

// The results are the same in each rounding mode.
bool InstCombine::foldFloat(Func &f, OpId op) {
  const Op def = f[op];
  const OpId x = f.operand(op, 0), y = f.operand(op, 1);
  const OpId minus_x = f[x].opc == Opcode::FNeg ? f.operand(x, 0) : OpId::None;
  const OpId minus_y = f[y].opc == Opcode::FNeg ? f.operand(y, 0) : OpId::None;
  if (def.opc == Opcode::FAdd && minus_y != OpId::None)
    return change(f, op, FloatNegation, Opcode::FSub, def.flags, {x, minus_y});
  if (def.opc == Opcode::FAdd && minus_x != OpId::None)
    return change(f, op, FloatNegation, Opcode::FSub, def.flags, {y, minus_x});
  if (def.opc == Opcode::FSub && minus_y != OpId::None)
    return change(f, op, FloatNegation, Opcode::FAdd, def.flags, {x, minus_y});
  if ((def.opc == Opcode::FMul || def.opc == Opcode::FDiv) && minus_x != OpId::None && minus_y != OpId::None)
    return change(f, op, FloatNegation, def.opc, def.flags, {minus_x, minus_y});
  if (f[y].opc != Opcode::ConstFP)
    return false;
  const bool is_double = m.types[def.type].bits == 64;
  const unsigned fraction = is_double ? 52 : 23, bias = is_double ? 1023 : 127;
  const uint64_t c = f.constBits(y), exponent = c >> fraction & (2 * bias + 1);
  if (def.opc == Opcode::FMul && c == uint64_t(bias + 1) << fraction)
    return change(f, op, FloatPowerOfTwo, Opcode::FAdd, def.flags, {x, x});
  // Neither C nor 1 / C may be 0, denormal or infinite.
  if (def.opc != Opcode::FDiv || c & lowBits(fraction) || !exponent || exponent >= 2 * bias)
    return false;
  const uint64_t sign = c & 1ull << (is_double ? 63 : 31);
  const OpId reciprocal = f.getConst(Opcode::ConstFP, def.type, sign | (2 * bias - exponent) << fraction);
  return change(f, op, FloatPowerOfTwo, Opcode::FMul, def.flags, {x, reciprocal});
}

// Replace memcmp() of up to 32 bytes that is only compared to 0 by loads of up
// to 8 bytes, of which the last one may overlap the one before.
bool InstCombine::foldMemcmp(Func &f, OpId op) {
  const OpId length = f.operand(op, 2);
  const uint64_t size = f[length].opc == Opcode::ConstInt ? f.constBits(length) : ~0ull;
  if (!size || size > 32 || !isTestedForZero(f, op))
    return false;
  const uint64_t part = std::min<uint64_t>(std::bit_floor(size), 8);
  const TypeId type = m.getIntType(8 * part), ptr = f[f.operand(op, 0)].type;
  auto load = [&](uint32_t i, uint64_t offset) {
    OpId from = f.operand(op, i);
    if (offset)
      from = f.insert(op, Opcode::GEP, ptr, InBounds, {from, getInt(f, m.getIntType(64), offset)}, 1);
    return f.insert(op, Opcode::Load, type, 0, {from});
  };
  OpId a = load(0, 0), b = load(1, 0);
  if (size != part) {
    a = f.insert(op, Opcode::Xor, type, 0, {a, b}), b = getInt(f, type, 0);
    for (uint64_t offset = part; offset < size; offset += part) {
      const uint64_t at = std::min(offset, size - part);
      const OpId differs = f.insert(op, Opcode::Xor, type, 0, {load(0, at), load(1, at)});
      a = f.insert(op, Opcode::Or, type, 0, {a, differs});
    }
  }
  const OpId differs = f.insert(op, Opcode::ICmp, m.getIntType(1), predFlags(Pred::NE), {a, b});
  return change(f, op, CompareMemory, Opcode::ZExt, 0, {differs});
}

// Compare x and x - 1 instead of counting all bits of x, if `op` compares the
// count with 1 or tells 0 and 1 from larger counts.
bool InstCombine::foldPopCount(Func &f, OpId op, uint64_t c) {
  const Pred p = getPred(f[op]);
  OpId count = f.operand(op, 0);
  while ((f[count].opc == Opcode::Trunc || f[count].opc == Opcode::ZExt) && width(f, count) >= 8)
    count = f.operand(count, 0);
  if (f[count].opc != Opcode::Call || m.calls[f[count].extra].kind != Intrinsic::Ctpop)
    return false;
  const bool is_less = (p == Pred::ULT || p == Pred::SLT) && c == 2;
  const bool is_more = (p == Pred::UGT || p == Pred::SGT) && c == 1;
  if (!is_less && !is_more && !(isEquality(p) && c == 1))
    return false;
  const OpId x = f.operand(count, 0);
  const TypeId type = f[x].type;
  const OpId below = f.insert(op, Opcode::Add, type, 0, {x, getInt(f, type, lowBits(width(f, x)))});
  if (is_less || is_more)
    return change(f, op, ComparePopCount, Opcode::ICmp, predFlags(is_less ? Pred::EQ : Pred::NE),
                  {f.insert(op, Opcode::And, type, 0, {x, below}), getInt(f, type, 0)});
  return change(f, op, ComparePopCount, Opcode::ICmp, predFlags(p == Pred::EQ ? Pred::UGT : Pred::ULE),
                {f.insert(op, Opcode::Xor, type, 0, {x, below}), below});
}

// An integer compared to the constant `c`.
bool InstCombine::foldMoreICmp(Func &f, OpId op, uint64_t c) {
  if (foldPopCount(f, op, c))
    return true;
  const Pred p = getPred(f[op]);
  const OpId x = f.operand(op, 0);
  const Op def = f[x];
  if (!isEquality(p))
    return false;
  // No value of the small type is as large.
  if (def.opc == Opcode::ZExt && isInt(f[f.operand(x, 0)].type) && c > lowBits(width(f, f.operand(x, 0))))
    return replace(f, op, CompareExtended, getInt(f, f[op].type, p == Pred::NE));
  // The address of an object is not null: (uintptr_t)&x != 0
  if (def.opc == Opcode::PtrToInt && !c && width(f, x) == 64) {
    const OpId pointer = f.operand(x, 0);
    return change(f, op, CompareExtended, Opcode::ICmp, predFlags(p),
                  {pointer, f.getConst(Opcode::ConstNull, f[pointer].type, 0)});
  }
  if (def.opc != Opcode::And || c || f[f.operand(x, 1)].opc != Opcode::ConstInt)
    return false;
  // GVN learns a range from the comparison. The sign alone is easier to test, and so are the high bits if the limit
  // does not fit in an instruction.
  const uint64_t mask = f.constBits(f.operand(x, 1)), limit = -mask & lowBits(width(f, x));
  if (!std::has_single_bit(limit) || limit == mask || limit == 1 || limit > INT32_MAX)
    return false;
  return change(f, op, CompareMasked, Opcode::ICmp, predFlags(p == Pred::EQ ? Pred::ULT : Pred::UGT),
                {f.operand(x, 0), getInt(f, def.type, limit - (p == Pred::NE))});
}

static bool isExt(Opcode o) { return o == Opcode::ZExt || o == Opcode::SExt; }

// The op takes what its operands were extended from.
bool InstCombine::extendBefore(Func &f, OpId op) {
  const Op def = f[op];
  const OpId x = f.operand(op, 0);
  const Op inner = f[x];
  if (!isInt(def.type) || !(inner.flags & NSW) || !f.hasOneUse(x) ||
      (inner.opc != Opcode::Add && inner.opc != Opcode::Sub && inner.opc != Opcode::Mul))
    return false;
  OpId wide[2];
  for (uint32_t i = 0; i != 2; ++i) {
    const OpId v = f.operand(x, i);
    if (f[v].opc != Opcode::ConstInt && !(isExt(f[v].opc) && f.hasOneUse(v) && isInt(f[f.operand(v, 0)].type)))
      return false;
  }
  for (uint32_t i = 0; i != 2; ++i) {
    const OpId v = f.operand(x, i);
    if (f[v].opc == Opcode::ConstInt)
      wide[i] = getInt(f, def.type, signExtend(f.constBits(v), width(f, x)));
    else
      wide[i] = f.insert(op, f[v].opc, def.type, f[v].flags, {f.operand(v, 0)});
  }
  return change(f, op, ExtendBefore, inner.opc, NSW, {wide[0], wide[1]});
}

// What miniopt has no folds for. `op` is a binary op, a cast, a comparison, a call or an extractelement.
bool InstCombine::foldMore(Func &f, OpId op) {
  const Op def = f[op];
  const OpId x = f.operand(op, 0), y = def.numOperands() > 1 ? f.operand(op, 1) : OpId::None;
  const bool has_const = y != OpId::None && f[y].opc == Opcode::ConstInt;
  switch (def.opc) {
  case Opcode::ICmp:
    return has_const && foldMoreICmp(f, op, f.constBits(y));
  case Opcode::SExt:
    return extendBefore(f, op);
  case Opcode::ExtractElement: {
    // SROA reads the parts of a slot of 8 bytes so.
    if (!has_const || f[x].opc != Opcode::BitCast || !isInt(def.type) || !isInt(f[f.operand(x, 0)].type))
      return false;
    const OpId whole = f.operand(x, 0);
    const uint64_t shift = f.constBits(y) * m.types[def.type].bits;
    if (shift >= width(f, whole))
      return false;
    const OpId v =
        shift ? f.insert(op, Opcode::LShr, f[whole].type, 0, {whole, getInt(f, f[whole].type, shift)}) : whole;
    return change(f, op, ElementOfInteger, Opcode::Trunc, 0, {v});
  }
  case Opcode::Call:
    if (const Intrinsic kind = m.calls[def.extra].kind; kind == Intrinsic::Memcmp) {
      return foldMemcmp(f, op);
    } else if (kind == Intrinsic::Strcpy) {
      const std::optional<uint64_t> n = stringLength(f, m, y);
      if (!n)
        return false;
      f.insert(op, Opcode::Call, void_type, 0,
               {x, y, getInt(f, m.getIntType(64), *n + 1), getInt(f, m.getIntType(1), 0),
                f.getConst(Opcode::ConstPoison, f[x].type, 0)},
               m.getMemIntrinsic(Intrinsic::Memcpy, 0, 0));
      return replace(f, op, CopyString, x);
    }
    return false;
  case Opcode::Shl:
    if (has_const && f[x].opc == Opcode::And && f[f.operand(x, 1)].opc == Opcode::ConstInt && f.hasOneUse(x))
      if (const OpId z = f.operand(x, 0);
          f[z].opc == Opcode::LShr && f.operand(z, 1) == y && f.constBits(y) < m.types[def.type].bits)
        return change(f, op, MaskInPlace, Opcode::And, 0,
                      {f.operand(z, 0), getInt(f, def.type, f.constBits(f.operand(x, 1)) << f.constBits(y))});
    break;
  case Opcode::Or:
    if (foldByteSwap(f, op))
      return true;
    if (!has_const)
      return false;
    break;
  case Opcode::And:
  case Opcode::Trunc:
  case Opcode::LShr:
    break;
  default:
    return isBinary(def.opc) && m.types[def.type].kind == TypeKind::Float && foldFloat(f, op);
  }
  const bool changed = dropUnread(f, op, ~0ull);
  stats.folds[DemandedBits] += changed;
  return changed;
}
} // namespace lamvil
