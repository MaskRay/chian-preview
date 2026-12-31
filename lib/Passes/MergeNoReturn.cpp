//===- MergeNoReturn.cpp - Merge equal blocks that do not return ----------===//
#include "Passes/OwnPasses.h"
#include "Support/IdTable.h"
#include <algorithm>

namespace lamvil {
// What an operand in `b` is to equal blocks: its place in the block or, from outside, the value itself. A value that
// dominates two blocks also dominates the merged one.
uint32_t MergeNoReturn::key(const Func &f, OpId v, BlockId b) const {
  return f[v].block == b ? ~place[v] : uint32_t(v);
}

uint64_t MergeNoReturn::hash(const Func &f, BlockId b) {
  uint64_t h = 0;
  uint32_t n = 0;
  for (OpId op : f.ops(b)) {
    const Op &def = f[op];
    place[op] = n++;
    h = hashFields(h, {{uint64_t(def.opc) << 48 | uint64_t(def.flags) << 32 | uint32_t(def.type),
                        hasWords(def.opc) ? 0 : def.extra}});
    for (OpId v : f.operands(op))
      h = hashFields(h, {{key(f, v, b)}});
  }
  return h;
}

bool MergeNoReturn::isEqual(const Func &f, BlockId x, BlockId y) const {
  OpId a = f.first(x), b = f.first(y);
  for (; a != OpId::None && b != OpId::None; a = f.next(a), b = f.next(b)) {
    const Op &p = f[a], &q = f[b];
    if (p.opc != q.opc || p.type != q.type || p.flags != q.flags || p.numOperands() != q.numOperands() ||
        f.attachments[a].meta != f.attachments[b].meta)
      return false;
    if (hasWords(p.opc) ? !std::ranges::equal(f.words(a), f.words(b)) : p.extra != q.extra)
      return false;
    for (uint32_t i = 0; i != p.numOperands(); ++i)
      if (key(f, f.operand(a, i), x) != key(f, f.operand(b, i), y))
        return false;
  }
  return a == b;
}

// What variables of `b` have depends on the way to `kept`, the block of both.
void MergeNoReturn::forgetVariables(Func &f, BlockId b, BlockId kept) {
  Vec<DebugRecord> records;
  auto collect = [&](uint32_t list) {
    f.forEachRecord(list, [&](const DebugRecord &r) {
      if (r.is_address || f.instance(r.instance).is_label)
        return;
      records.push(temp, r);
      f.record(&r - f.allRecords().data()).is_erased = true;
    });
  };
  collect(f.recordsAt(b));
  for (OpId op : f.ops(b))
    collect(f.recordsAfter(op));
  for (DebugRecord &r : records) {
    r.value = OpId::None, r.offset = r.pointee_offset = 0, r.is_indirect = r.is_home = false;
    f.addRecord(r, OpId::None, kept);
  }
}

bool MergeNoReturn::run(Func &f) {
  struct Entry {
    uint64_t hash;
    BlockId block;
    auto operator<=>(const Entry &) const = default;
  };
  Vec<Entry> entries;
  place.extend(temp, f.numOps());
  for (uint32_t i = 1; i < f.numBlocks(); ++i)
    if (const BlockId b = BlockId(i); f.first(b) != OpId::None && f[f.last(b)].opc == Opcode::Unreachable &&
                                      f[f.first(b)].opc != Opcode::Phi)
      entries.push(temp, {hash(f, b), b});
  if (entries.size() < 2)
    return false;
  std::ranges::sort(entries);
  bool changed = false, is_decided = false;
  const Entry *kept = entries.begin();
  for (const Entry &e : entries) {
    if (&e == kept)
      continue;
    if (e.hash != kept->hash || !isEqual(f, kept->block, e.block)) {
      kept = &e;
      continue;
    }
    if (f.hasRecords())
      for (BlockId b : {kept->block, e.block})
        forgetVariables(f, b, kept->block);
    while (uint32_t n = f.numPreds(e.block)) {
      const Edge edge = f.predEdge(e.block, n - 1);
      f.addPred(kept->block, edge, 0);
      f.removePred(e.block, n - 1);
      const BlockRange succs = f.succs(edge.block);
      is_decided |= std::ranges::all_of(succs, [&](BlockId s) { return s == succs[0]; });
    }
    f.eraseBlock(e.block);
    changed = true;
  }
  if (changed)
    dt.of = nullptr;
  return is_decided;
}
} // namespace lamvil
