//===- SplitCopies.cpp - Store what was just stored to the source ---------===//
#include "Passes/OwnPasses.h"
#include <algorithm>
#include <bit>

namespace lamvil {
// Finds the stores that `size` bytes at `pointer` have their values from before `op`.
bool SplitCopies::findParts(const Func &f, OpId op, OpId pointer, uint64_t size) {
  parts.clear();
  const MemoryRef from = aa.getRef(pointer, size, 0);
  const uint64_t all = lowBits(size);
  uint64_t seen = 0;
  for (unsigned budget = max_steps; budget; --budget) {
    if (const OpId previous = f.prev(op); previous != OpId::None) {
      op = previous;
    } else if (const BlockId b = f[op].block; f.numPreds(b) == 1) {
      op = f.last(f.preds(b)[0]);
    } else {
      return false;
    }
    const Op &def = f[op];
    // The other bytes are padding.
    if (def.opc == Opcode::Call && m.calls[def.extra].kind == Intrinsic::LifetimeStart &&
        contains(f.operands(op), from.object))
      return seen;
    if (!aa.isClobber(def) || !aa.mayWrite(op, from))
      continue;
    if (def.opc != Opcode::Store || def.flags & Volatile)
      return false;
    const MemoryRef to = aa.getRef(op);
    const TypeInfo &t = m.types[f[f.operand(op, 0)].type];
    const uint64_t offset = to.offset - from.offset;
    if (to.anchor != from.anchor || offset >= size || t.size > size - offset ||
        (t.kind != TypeKind::Ptr && t.bits != 8 * t.size))
      return false;
    const uint64_t bytes = lowBits(t.size) << offset;
    if ((seen & bytes) == bytes)
      continue;
    if (seen & bytes || parts.size() == max_parts)
      return false;
    seen |= bytes;
    parts.push(temp, {op, offset});
    if (seen == all)
      return true;
  }
  return false;
}

// Stores the parts to `pointer` before `op`.
void SplitCopies::storeParts(Func &f, OpId op, OpId pointer, unsigned align) {
  std::ranges::sort(parts, {}, &Part::offset);
  for (const Part &part : parts) {
    OpId to = pointer;
    if (part.offset)
      to = f.insert(op, Opcode::GEP, f[pointer].type, InBounds,
                    {pointer, f.getConst(Opcode::ConstInt, m.getIntType(64), part.offset)}, 1);
    const unsigned known = part.offset ? std::min(align, unsigned(std::countr_zero(part.offset))) : align;
    f.insert(op, Opcode::Store, void_type, known, {f.operand(part.store, 0), to});
  }
}

void SplitCopies::run(Func &f) {
  aa.init(f);
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op = f.first(BlockId(b)), next; op != OpId::None; op = next) {
      next = f.next(op);
      const Op &def = f[op];
      if (def.opc == Opcode::Call && m.calls[def.extra].kind == Intrinsic::Memcpy) {
        const OpId length = f.operand(op, 2);
        if (f[length].opc != Opcode::ConstInt || !f.constBits(length) || f.constBits(length) > max_size ||
            f.constBits(f.operand(op, 3)) ||
            !findParts(f, op, f.operand(op, 1), f.constBits(length)))
          continue;
        storeParts(f, op, f.operand(op, 0), m.calls[def.extra].dst_align);
        f.erase(op);
      } else if (def.opc == Opcode::Store && !(def.flags & Volatile)) {
        // A copy of a small object.
        const OpId v = f.operand(op, 0);
        if (f[v].opc != Opcode::Load || f[v].flags & Volatile || !f.hasOneUse(v) ||
            f[aa.getRef(v).object].opc != Opcode::Alloca ||
            !findParts(f, v, f.operand(v, 0), m.types[f[v].type].size) || parts.size() < 2)
          continue;
        storeParts(f, op, f.operand(op, 1), def.flags & AlignMask);
        f.erase(op);
        f.erase(v);
      }
    }
}
} // namespace lamvil
