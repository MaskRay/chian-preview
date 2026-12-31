//===- MergeAccesses.cpp - One access for neighbours in memory ------------===//
#include "Passes/OwnPasses.h"
#include "Passes/Simplify.h"
#include <bit>

using namespace lamvil;

// What `store`, which is not volatile, writes.
MergeAccesses::Row MergeAccesses::describe(const Func &f, OpId store) const {
  const MemoryRef to = aa.getRef(store);
  OpId v = f.operand(store, 0);
  const TypeInfo &t = m.types[f[v].type];
  Row row{Row::Other, to.anchor, to.offset, uint32_t(t.size), 1, store, store};
  if ((t.kind != TypeKind::Int && t.kind != TypeKind::Float && t.kind != TypeKind::Ptr) || t.size > 8 ||
      (t.kind != TypeKind::Ptr && t.bits != 8 * t.size))
    return row;
  const Opcode opc = f[v].opc;
  if (opc == Opcode::ConstInt || opc == Opcode::ConstFP || opc == Opcode::ConstNull) {
    row.kind = Row::Constant;
    row.bits = opc == Opcode::ConstNull ? 0 : f.constBits(v) & lowBits(8 * t.size);
  } else if (opc == Opcode::Load && f.hasOneUse(v) && !(f[v].flags & Volatile) && f[v].block == f[store].block) {
    const MemoryRef from = aa.getRef(v);
    row.kind = Row::Copy;
    row.from = from.anchor, row.from_offset = from.offset;
    row.lowest_load = row.last_load = v;
  } else if (t.kind == TypeKind::Int && !isConstant(opc)) {
    row.kind = Row::Part;
    if (opc == Opcode::Trunc && m.types[f[f.operand(v, 0)].type].bits <= 64) {
      v = f.operand(v, 0);
      if (f[v].opc == Opcode::LShr && f[f.operand(v, 1)].opc == Opcode::ConstInt)
        row.shift = f.constBits(f.operand(v, 1)), v = f.operand(v, 0);
    }
    row.from = v;
  }
  return row;
}

// Makes `a` the row of both, if they are one number in memory. `b` is the later one.
bool MergeAccesses::join(const Func &f, Row &a, const Row &b) const {
  const uint32_t size = a.size;
  if (a.kind != b.kind || a.kind == Row::Other || a.size != b.size || a.to != b.to)
    return false;
  const bool is_up = b.offset == a.offset + int64_t(size);
  if (!is_up && a.offset != b.offset + int64_t(size))
    return false;
  const Row &low = is_up ? a : b, &high = is_up ? b : a;
  Row both = low;
  both.size = 2 * size;
  both.num_stores = a.num_stores + b.num_stores;
  both.last_store = b.last_store;
  if (a.kind == Row::Constant) {
    if (size >= 8 ? low.bits || high.bits || size == max_zeros : false)
      return false;
    if (size < 8)
      both.bits = low.bits | high.bits << (8 * size);
  } else if (size == 8) {
    return false;
  } else if (a.kind == Row::Part) {
    const TypeInfo &t = m.types[f[a.from].type];
    if (a.from != b.from || t.kind != TypeKind::Int)
      return false;
    const bool is_little = high.shift == low.shift + 8 * size, is_big = low.shift == high.shift + 8 * size;
    if ((is_little ? low.is_swapped || high.is_swapped : !is_big || (size > 1 && !(low.is_swapped && high.is_swapped))))
      return false;
    both.is_swapped = is_big;
    both.shift = std::min(low.shift, high.shift);
    if (both.shift + 16 * size > t.bits)
      return false;
  } else {
    // Not in the other order: in a loop that moves an element along, the load would wait for a store of one half.
    if (a.from != b.from || high.from_offset != low.from_offset + int64_t(size) ||
        place[a.last_load].epoch != place[b.last_load].epoch)
      return false;
    both.last_load = place[a.last_load].number > place[b.last_load].number ? a.last_load : b.last_load;
  }
  a = both;
  return true;
}

void MergeAccesses::replaceStores(Func &f, const Row &row) {
  const OpId before = row.last_store;
  const TypeId type = row.size > 8 ? m.getBytesType(row.size) : m.getIntType(8 * row.size);
  OpId v;
  if (row.kind == Row::Constant) {
    v = f.getConst(row.size > 8 ? Opcode::ConstNull : Opcode::ConstInt, type, row.size > 8 ? 0 : row.bits);
  } else if (row.kind == Row::Copy) {
    v = f.insert(row.last_load, Opcode::Load, type, f[row.lowest_load].flags & AlignMask,
                 {f.operand(row.lowest_load, 0)});
  } else {
    v = row.from;
    if (row.shift)
      v = f.insert(before, Opcode::LShr, f[v].type, 0, {v, f.getConst(Opcode::ConstInt, f[v].type, row.shift)});
    if (f[v].type != type)
      v = f.insert(before, Opcode::Trunc, type, 0, {v});
    if (row.is_swapped)
      v = swapBytes(f, m, before, v);
  }
  f.insert(before, Opcode::Store, void_type, f[row.lowest_store].flags & AlignMask,
           {v, f.operand(row.lowest_store, 1)});
}

// Ends the row of stores without other accesses between them.
bool MergeAccesses::flush(Func &f) {
  bool changed = false;
  uint32_t first = 0;
  for (const Row &row : rows) {
    if (row.num_stores > 1) {
      replaceStores(f, row);
      for (uint32_t i = first; i != first + row.num_stores; ++i) {
        // The new store is in the place of the last one.
        if (stores[i] != row.last_store)
          recordLostStore(f, m, stores[i]);
        f.erase(stores[i]);
      }
      changed = true;
    }
    first += row.num_stores;
  }
  // Two neighbours that stay two stores: STP does both.
  for (uint32_t i = 0; m.target.isAArch64() && i + 1 < rows.size(); ++i) {
    const Row &a = rows[i], &b = rows[i + 1];
    if (a.num_stores == 1 && b.num_stores == 1 && a.size == b.size && a.to == b.to &&
        (a.offset + a.size == b.offset || b.offset + b.size == a.offset))
      f.moveBefore(rows[++i].last_store, a.last_store);
  }
  rows.clear();
  stores.clear();
  return changed;
}

// Whether the load `op` may read what a store of the rows writes.
bool MergeAccesses::mayRead(OpId op) const {
  if (stores.size() > max_passed)
    return true;
  const MemoryRef from = aa.getRef(op);
  return std::any_of(stores.begin(), stores.end(), [&](OpId store) { return aa.mayWrite(store, from); });
}

// Adds the bytes of which `v` is the or, shifted left by `shift`.
bool MergeAccesses::collectBytes(const Func &f, OpId v, uint32_t shift) {
  const Op &def = f[v];
  auto inner = [&](uint32_t n, uint32_t by) {
    const OpId x = f.operand(v, n);
    return f[x].block == def.block && f.hasOneUse(x) && collectBytes(f, x, shift + by);
  };
  if (def.opc == Opcode::Or)
    return inner(0, 0) && inner(1, 0);
  if (def.opc == Opcode::Shl)
    return f[f.operand(v, 1)].opc == Opcode::ConstInt && f.constBits(f.operand(v, 1)) < 64 &&
           inner(0, f.constBits(f.operand(v, 1)));
  if (def.opc == Opcode::ZExt)
    return inner(0, 0);
  if (def.opc != Opcode::Load || def.flags & Volatile || m.types[def.type].kind != TypeKind::Int ||
      m.types[def.type].bits != 8 || shift % 8 || bytes.size() == 8)
    return false;
  bytes.push(temp, {v, shift / 8});
  return true;
}

// Reads the number `root`, the or of bytes, at once.
bool MergeAccesses::mergeLoads(Func &f, OpId root) {
  bytes.clear();
  const TypeId type = f[root].type;
  if (m.types[type].kind != TypeKind::Int || !collectBytes(f, root, 0))
    return false;
  const uint32_t size = bytes.size();
  if (!std::has_single_bit(size) || size == 1)
    return false;
  uint32_t first = ~0u;
  OpId lowest = bytes[0].load, last = lowest;
  for (const Byte &b : bytes) {
    first = std::min(first, b.position);
    if (place[b.load].epoch != place[last].epoch)
      return false;
    if (place[b.load].number > place[last].number)
      last = b.load;
    if (aa.getRef(b.load).offset < aa.getRef(lowest).offset)
      lowest = b.load;
  }
  const MemoryRef from = aa.getRef(lowest);
  uint32_t seen = 0;
  bool is_little = true, is_big = true;
  for (const Byte &b : bytes) {
    const MemoryRef ref = aa.getRef(b.load);
    const uint64_t n = ref.offset - from.offset;
    if (ref.anchor != from.anchor || n >= size)
      return false;
    seen |= 1u << n;
    is_little &= b.position - first == n;
    is_big &= b.position - first == size - 1 - n;
  }
  if (seen != (1u << size) - 1 || (!is_little && !is_big) || 8 * (first + size) > m.types[type].bits)
    return false;
  OpId v = f.insert(last, Opcode::Load, m.getIntType(8 * size), f[lowest].flags & AlignMask, {f.operand(lowest, 0)});
  if (is_big)
    v = swapBytes(f, m, last, v);
  if (f[v].type != type)
    v = f.insert(last, Opcode::ZExt, type, 0, {v});
  if (first)
    v = f.insert(last, Opcode::Shl, type, 0, {v, f.getConst(Opcode::ConstInt, type, 8 * first)});
  f.replaceAllUses(root, v);
  return true;
}

// No address gets a new use that lets it escape, so what is known of them stays valid.
bool MergeAccesses::run(Func &f) {
  aa.init(f);
  place.assign(temp, f.numOps(), {});
  bool changed = false;
  for (uint32_t b = 0; b != f.numBlocks(); ++b) {
    ors.clear();
    uint32_t epoch = 0, number = 0;
    for (OpId op = f.first(BlockId(b)), next; op != OpId::None; op = next) {
      next = f.next(op);
      const Op &def = f[op];
      place[op] = {epoch, number++};
      if (def.opc == Opcode::Or) {
        ors.push(temp, op);
      } else if (def.opc == Opcode::Store && !(def.flags & Volatile)) {
        ++epoch;
        stores.push(temp, op);
        rows.push(temp, describe(f, op));
        while (rows.size() > 1 && join(f, rows[rows.size() - 2], rows.back()))
          rows.pop();
      } else if (def.opc == Opcode::Load && !(def.flags & Volatile) && !mayRead(op)) {
        // The stores can go past it.
      } else if (def.opc == Opcode::Load || def.opc == Opcode::Store) {
        epoch += (def.flags & Volatile) != 0;
        changed |= flush(f);
      } else if (def.opc == Opcode::Call || def.opc == Opcode::Invoke) {
        if (const CallInfo &call = m.calls[def.extra]; !call.speculatable) {
          ++epoch;
          changed |= flush(f);
        }
      }
    }
    changed |= flush(f);
    // The whole number comes after its parts.
    while (!ors.empty())
      if (const OpId op = ors.pop(); f[op].opc == Opcode::Or && f.hasUses(op))
        changed |= mergeLoads(f, op);
  }
  if (changed)
    f.removeDead(m);
  return changed;
}
