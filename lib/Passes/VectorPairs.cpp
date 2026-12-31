//===- VectorPairs.cpp - What miniopt's loop vectorization does not have --===//
#include "Passes/Passes.h"

namespace lamvil {
// The induction whose old or new value `op` truncates, or null.
const Induction *LoopVectorize::truncatedInduction(const Func &f, OpId op) const {
  if (f[op].opc == Opcode::Trunc)
    for (const Induction &i : inductions)
      if (f.operand(op, 0) == i.phi || f.operand(op, 0) == i.next)
        return &i;
  return nullptr;
}

// Finds loads, and stores, of two neighbours in steps of two, as of complex numbers. The second load moves up to the
// first, the first store down to the second.
void LoopVectorize::findPairs(const Func &f) {
  for (uint32_t y = 0; y != accesses.size(); ++y)
    for (uint32_t x = y; x-- && accesses[y].partner == ~0u;) {
      Access &a = accesses[x], &c = accesses[y];
      if (a.group != c.group)
        continue;
      const bool is_store = f[a.op].opc == Opcode::Store;
      if (a.partner == ~0u && f[a.op].opc == f[c.op].opc && a.size == c.size && a.step == 2 * int64_t(a.size) &&
          (a.offset + a.size == c.offset || c.offset + c.size == a.offset) && (a.size >= 4 || m.target.isAArch64()) &&
          accessedType(f, a.op) == accessedType(f, c.op))
        a.partner = y, c.partner = x;
      else if (is_store || f[c.op].opc == Opcode::Store)
        break;
    }
}

// The elements first, first + odd, first + step, first + step + odd, ... of `a` followed by `b`.
OpId LoopVectorize::shuffle(Func &f, OpId a, OpId b, uint32_t first, uint32_t step, uint32_t odd) {
  mask.clear();
  for (uint32_t i = 0; i != width; i += 2) {
    mask.push(temp, first + i / 2 * step);
    mask.push(temp, first + i / 2 * step + odd);
  }
  return emit(f, vector_body, Opcode::ShuffleVector, f[a].type, width, {a, b}, f.addWords(mask));
}

// Accesses both halves of each step. `a` is the first load or the second store.
void LoopVectorize::widenPair(Func &f, const Access &a) {
  const Access &other = accesses[a.partner], &low = a.offset + a.size == other.offset ? a : other,
               &high = &low == &a ? other : a;
  const Op def = f[a.op];
  const bool is_store = def.opc == Opcode::Store;
  const TypeId type = m.getVectorType(accessedType(f, a.op), width);
  const OpId address = getScalar(f, f.operand(a.op, is_store));
  const uint32_t extra = def.extra == f[other.op].extra ? def.extra : 0,
                 align = std::min(def.flags & AlignMask, f[other.op].flags & AlignMask);
  for (uint32_t p = 0; p != parts; ++p) {
    OpId at[2];
    for (uint32_t i = 0; i != 2; ++i)
      at[i] = emit(f, vector_body, Opcode::GEP, f[address].type, 0,
                   {address, getInt(f, low.offset - a.offset + (2 * p + i) * width * a.size)}, 1);
    if (is_store) {
      const OpId x = getVector(f, f.operand(low.op, 0), p), y = getVector(f, f.operand(high.op, 0), p);
      for (uint32_t i = 0; i != 2; ++i)
        emit(f, vector_body, Opcode::Store, void_type, align, {shuffle(f, x, y, i * width / 2, 1, width), at[i]},
             extra);
    } else {
      const OpId x = emit(f, vector_body, Opcode::Load, type, align, {at[0]}, extra);
      const OpId y = emit(f, vector_body, Opcode::Load, type, align, {at[1]}, extra);
      vectors[index_of[low.op] * parts + p] = shuffle(f, x, y, 0, 4, 2);
      vectors[index_of[high.op] * parts + p] = shuffle(f, x, y, 1, 4, 2);
    }
  }
}

// Replaces a loop that does nothing but copy or fill `count` neighbours.
bool LoopVectorize::replaceByCall(Func &f, uint64_t count) {
  const bool is_copy = accesses.size() == 2;
  if (accesses.size() > 2 || !checks.empty() || !reductions.empty() || (is_copy && accesses[1].group == 0))
    return false;
  const Access to = accesses[is_copy];
  const OpId store = to.op;
  if (f[store].opc != Opcode::Store)
    return false;
  const OpId value = f.operand(store, 0);
  if (is_copy ? value != accesses[0].op
              : (f[value].opc != Opcode::ConstInt && f[value].opc != Opcode::ConstFP) || f.constBits(value))
    return false;
  for (const Access &a : accesses)
    if (a.step != accesses[0].step || (a.step != a.size && a.step != -int64_t(a.size)))
      return false;
  if (!std::ranges::all_of(body,
                           [&](OpId op) { return op == store || f[op].opc == Opcode::Phi || isRemovable(m, f[op]); }))
    return false;

  removeLoop(f);
  // The addresses are now those of the last iteration.
  auto lowest = [&](OpId address) {
    return to.step < 0
               ? address
               : f.insert(store, Opcode::GEP, f[address].type, 0, {address, getInt(f, -(count - 1) * to.size)}, 1);
  };
  const OpId dst = lowest(f.operand(store, 1));
  const OpId src = is_copy ? lowest(f.operand(value, 0)) : f.getConst(Opcode::ConstInt, m.getIntType(8), 0);
  f.insert(store, Opcode::Call, void_type, 0,
           {dst, src, getInt(f, count * to.size), f.getConst(Opcode::ConstInt, m.getIntType(1), 0),
            f.getConst(Opcode::ConstPoison, f[dst].type, 0)},
           m.getMemIntrinsic(is_copy ? Intrinsic::Memcpy : Intrinsic::Memset, 0, 0));
  eraseWithOperands(f, m, store);
  return true;
}
} // namespace lamvil
