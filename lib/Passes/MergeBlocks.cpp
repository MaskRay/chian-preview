//===- MergeBlocks.cpp - Merge equal blocks -----------------------------===//
#include "Passes/OwnPasses.h"
#include "Support/DenseMap.h"
#include "Support/IdTable.h"
#include <algorithm>

namespace lamvil {
// What an operand in `b` is to equal blocks: its place in the block or, from outside, the value itself. A value that
// dominates two blocks also dominates the merged one.
uint32_t MergeBlocks::key(const Func &f, OpId v, BlockId b) const {
  return f[v].block == b ? ~place[v] : uint32_t(v);
}

uint64_t MergeBlocks::hash(const Func &f, BlockId b) {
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
  for (BlockId s : f.succs(b)) {
    h = hashFields(h, {{uint32_t(s)}});
    for (OpId phi : f.phis(s))
      h = hashFields(h, {{key(f, f.operand(phi, f.predIndex(b, 0)), b)}});
  }
  return h;
}

bool MergeBlocks::isEqual(const Func &f, BlockId x, BlockId y) const {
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
  if (a != b || !std::ranges::equal(f.succs(x), f.succs(y)))
    return false;
  for (BlockId s : f.succs(x))
    for (OpId phi : f.phis(s))
      if (key(f, f.operand(phi, f.predIndex(x, 0)), x) != key(f, f.operand(phi, f.predIndex(y, 0)), y))
        return false;
  return true;
}

// Whether something reads a value of `b` but `b` and the phis behind it: `b` then dominates its successor, and the block
// that is equal is in a loop there.
bool MergeBlocks::isReadOutside(const Func &f, BlockId b) const {
  for (BlockId s : f.succs(b))
    for (OpId op : f.ops(b))
      for (UseRef u : f.uses(op))
        if (f[u.user].block != b && !(f.isPhiOf(u.user, s) && u.n == f.predIndex(b, 0)))
          return true;
  return false;
}

// What variables of `b` have depends on the way to `kept`, the block of both.
void MergeBlocks::forgetVariables(Func &f, BlockId b, BlockId kept) {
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

bool MergeBlocks::run(Func &f) {
  struct Entry {
    uint64_t hash;
    BlockId block;
  };
  Vec<Entry> entries;
  place.extend(temp, f.numOps());
  for (uint32_t i = 1; i < f.numBlocks(); ++i)
    if (const BlockId b = BlockId(i); f.first(b) != OpId::None && f[f.first(b)].opc != Opcode::Phi) {
      const Opcode end = f[f.last(b)].opc;
      if (end == Opcode::Unreachable || end == Opcode::Ret || (end == Opcode::Br && f.numPreds(f.succs(b)[0]) > 1))
        entries.push(temp, {hash(f, b), b});
    }
  if (entries.size() < 2)
    return false;
  bool changed = false, is_decided = false;
  // The last block with each hash. The hashes depend on the numbers of callees, and the order of the merges must not.
  DenseMap<uint64_t, BlockId> blocks;
  for (const Entry &e : entries) {
    const auto [it, is_new] = blocks.try_emplace(e.hash, e.block);
    const BlockId kept = it->second;
    if (is_new)
      continue;
    if (!isEqual(f, kept, e.block) || isReadOutside(f, kept) || isReadOutside(f, e.block)) {
      it->second = e.block;
      continue;
    }
    for (OpId a = f.first(kept), b = f.first(e.block); a != OpId::None; a = f.next(a), b = f.next(b))
      f.attachments[a].loc = f.mergeLocs(f.attachments[a].loc, f.attachments[b].loc);
    if (f.hasRecords())
      for (BlockId b : {kept, e.block})
        forgetVariables(f, b, kept);
    while (uint32_t n = f.numPreds(e.block)) {
      const Edge edge = f.predEdge(e.block, n - 1);
      f.addPred(kept, edge, 0);
      f.removePred(e.block, n - 1);
      const BlockRange succs = f.succs(edge.block);
      is_decided |= std::ranges::all_of(succs, [&](BlockId s) { return s == succs[0]; });
    }
    for (BlockId s : f.succs(e.block))
      f.removePred(s, f.predIndex(e.block, 0));
    f.eraseBlock(e.block);
    changed = true;
  }
  if (changed)
    dt.of = nullptr;
  return is_decided;
}
} // namespace lamvil
