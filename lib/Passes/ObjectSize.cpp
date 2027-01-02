//===- ObjectSize.cpp - Sizes of objects that are computed at run time ----===//
#include "Passes/OwnPasses.h"

namespace lamvil {
namespace {
// What is known of a pointer: the size of its object and its offset in it, as values of i64.
struct Extent {
  OpId size, offset;
};

class Evaluator {
  // Bounds the depth and the code of a query. A pointer that a loop carries on is computed from itself and runs out.
  static constexpr unsigned max_steps = 32;
  unsigned steps = 0;
  Func &f;
  const ModuleInfo &m;
  const TypeId i64, i1;
  const bool is_least;

  bool isConstant(OpId v) const { return f[v].opc == Opcode::ConstInt; }
  OpId constant(uint64_t value) { return f.getConst(Opcode::ConstInt, i64, value); }
  // These insert in front of `before`, unless the result is an operand or a constant.
  OpId extend(Opcode opc, OpId v, OpId before);
  OpId binary(Opcode opc, OpId a, OpId b, OpId before);
  OpId merge(BlockId b, std::span<const OpId> values);
  bool visit(OpId ptr, Extent *out);

public:
  Evaluator(Func &f, const ModuleInfo &m, TypeId i64, TypeId i1, bool is_least)
      : f(f), m(m), i64(i64), i1(i1), is_least(is_least) {}
  // Returns whether the extent of `ptr` can be computed. With `out`, which only a pointer for which it can be may
  // have, inserts the code for it next to the definitions that it follows.
  bool walk(OpId ptr, Extent *out) { return steps = max_steps, visit(ptr, out); }
  // size < offset ? 0 : size - offset, unsigned, so that a negative offset gives 0, too.
  OpId remaining(const Extent &e, OpId before);
};
} // namespace

OpId Evaluator::extend(Opcode opc, OpId v, OpId before) {
  const uint32_t bits = m.types[f[v].type].bits;
  if (bits >= 64)
    return v;
  if (!isConstant(v))
    return f.insert(before, opc, i64, 0, {v});
  const uint64_t value = f.constBits(v) & lowBits(bits);
  return constant(opc == Opcode::SExt && value >> (bits - 1) ? value | ~lowBits(bits) : value);
}

OpId Evaluator::binary(Opcode opc, OpId a, OpId b, OpId before) {
  if (isConstant(a) && isConstant(b)) {
    const uint64_t x = f.constBits(a), y = f.constBits(b);
    return constant(opc == Opcode::Add ? x + y : opc == Opcode::Sub ? x - y : x * y);
  }
  const uint64_t neutral = opc == Opcode::Mul;
  if (isConstant(b) && f.constBits(b) == neutral)
    return a;
  if (opc != Opcode::Sub && isConstant(a) && f.constBits(a) == neutral)
    return b;
  return f.insert(before, opc, i64, 0, {a, b});
}

OpId Evaluator::merge(BlockId b, std::span<const OpId> values) {
  if (std::ranges::all_of(values, [&](OpId v) { return v == values[0]; }))
    return values[0];
  const OpId phi = f.create(Opcode::Phi, i64, 0, values);
  f.insertBefore(f.first(b), phi);
  return phi;
}

bool Evaluator::visit(OpId ptr, Extent *out) {
  if (!steps)
    return false;
  --steps;
  // Inserting ops moves the others.
  const Opcode opc = f[ptr].opc;
  const uint64_t extra = f[ptr].extra;
  const uint32_t num_operands = f[ptr].numOperands();
  auto step = [&](uint32_t i, Extent *e) { return visit(f.operand(ptr, i), out ? e : nullptr); };
  switch (opc) {
  case Opcode::ConstNull:
    // No object on this path: its size is the unknown one, and another path can still have one.
    if (out)
      *out = {constant(is_least ? 0 : ~0ull), constant(0)};
    return true;
  case Opcode::ConstSymbol:
    if (!hasObjectSize(m, extra, is_least))
      return false;
    if (out)
      *out = {constant(m.symbols[extra].size), constant(int64_t(f.symbolOffset(ptr)))};
    return true;
  case Opcode::Alloca:
    if (out) {
      const OpId count = num_operands ? extend(Opcode::ZExt, f.operand(ptr, 0), ptr) : constant(1);
      *out = {binary(Opcode::Mul, count, constant(m.types[TypeId(extra)].size), ptr), constant(0)};
    }
    return true;
  case Opcode::GEP: {
    Extent base;
    if (!step(0, &base))
      return false;
    if (out) {
      const OpId index = extend(Opcode::SExt, f.operand(ptr, 1), ptr);
      const OpId bytes = binary(Opcode::Mul, index, constant(extra), ptr);
      *out = {base.size, binary(Opcode::Add, base.offset, bytes, ptr)};
    }
    return true;
  }
  case Opcode::Select: {
    Extent a, b;
    if (!step(1, &a) || !step(2, &b))
      return false;
    if (out) {
      const OpId c = f.operand(ptr, 0);
      auto select = [&](OpId x, OpId y) { return x == y ? x : f.insert(ptr, Opcode::Select, i64, 0, {c, x, y}); };
      *out = {select(a.size, b.size), select(a.offset, b.offset)};
    }
    return true;
  }
  case Opcode::Phi: {
    const BlockId block = f[ptr].block;
    Vec<OpId> sizes, offsets;
    for (uint32_t i = 0; i != num_operands; ++i) {
      Extent e;
      if (!step(i, &e))
        return false;
      if (out)
        sizes.push(f.temp(), e.size), offsets.push(f.temp(), e.offset);
    }
    if (out)
      *out = {merge(block, sizes), merge(block, offsets)};
    return true;
  }
  case Opcode::Call:
  case Opcode::Invoke: {
    if (const OpId same = returnedArgument(f, m, ptr); same != OpId::None)
      return visit(same, out);
    const std::optional<Allocation> a = allocationOf(f, m, ptr);
    if (!a)
      return false;
    OpId size = a->size, count = a->count;
    // A product is checked for overflow against a constant factor.
    if (count != OpId::None) {
      if (!isConstant(size))
        std::swap(size, count);
      if (!isConstant(size))
        return false;
      uint64_t product;
      if (isConstant(count) && (__builtin_mul_overflow(f.constBits(size), f.constBits(count), &product) ||
                                int64_t(product) < 0))
        return false;
    }
    if (out) {
      size = extend(Opcode::ZExt, size, ptr);
      if (count != OpId::None) {
        count = extend(Opcode::ZExt, count, ptr);
        const uint64_t factor = f.constBits(size);
        size = binary(Opcode::Mul, count, size, ptr);
        if (!isConstant(count) && factor > 1) {
          const OpId is_too_large =
              f.insert(ptr, Opcode::ICmp, i1, predFlags(Pred::UGT), {count, constant(INT64_MAX / factor)});
          size = f.insert(ptr, Opcode::Select, i64, 0, {is_too_large, constant(is_least ? 0 : ~0ull), size});
        }
      }
      *out = {size, constant(0)};
    }
    return true;
  }
  default:
    return false;
  }
}

OpId Evaluator::remaining(const Extent &e, OpId before) {
  if (isConstant(e.offset) && !f.constBits(e.offset))
    return e.size;
  const OpId is_outside = f.insert(before, Opcode::ICmp, i1, predFlags(Pred::ULT), {e.size, e.offset});
  const OpId inside = binary(Opcode::Sub, e.size, e.offset, before);
  return f.insert(before, Opcode::Select, i64, 0, {is_outside, constant(0), inside});
}

OpId emitObjectSize(Func &f, const ModuleInfo &m, OpId query) {
  const OpId ptr = f.operand(query, 0), least = f.operand(query, 1);
  Evaluator evaluator(f, m, f[query].type, f[least].type, f.constBits(least));
  if (!evaluator.walk(ptr, nullptr))
    return OpId::None;
  Extent e;
  evaluator.walk(ptr, &e);
  return evaluator.remaining(e, query);
}
} // namespace lamvil
