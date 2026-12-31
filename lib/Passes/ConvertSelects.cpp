//===- ConvertSelects.cpp - Branches in place of selects in loops ---------===//
#include "Passes/OwnPasses.h"
#include <algorithm>

namespace lamvil {
// Cycles until the result of `def` is there, on current processors.
static unsigned latencyOf(const Op &def) {
  switch (def.opc) {
  case Opcode::Load:
    return 5;
  case Opcode::Mul:
    return 3;
  case Opcode::UDiv:
  case Opcode::SDiv:
  case Opcode::URem:
  case Opcode::SRem:
  case Opcode::FDiv:
    return 13;
  case Opcode::FAdd:
  case Opcode::FSub:
  case Opcode::FMul:
    return 4;
  case Opcode::Call:
  case Opcode::Invoke:
    return 20;
  case Opcode::Phi:
  case Opcode::Trunc:
  case Opcode::ZExt:
  case Opcode::PtrToInt:
  case Opcode::PtrToAddr:
  case Opcode::IntToPtr:
  case Opcode::BitCast:
  case Opcode::Freeze:
  case Opcode::GEP:
    return 0;
  default:
    return 1;
  }
}

bool ConvertSelects::isCandidate(const Func &f, OpId op) const {
  const Op &def = f[op];
  const TypeInfo &t = m.types[def.type];
  if (def.opc != Opcode::Select || (t.kind != TypeKind::Ptr && (t.kind != TypeKind::Int || t.bits < 8 || t.bits > 64)))
    return false;
  // The next step in a tree. Which way it goes is hard to predict.
  OpId v = op;
  while (f.hasOneUse(v)) {
    const OpId user = (*f.uses(v).begin()).user;
    if (f[user].opc == Opcode::Load)
      return false;
    if (f[user].opc != Opcode::GEP)
      break;
    v = user;
  }
  return true;
}

// Whether `op` halves or doubles a number that changes in the loop, as a binary search or a walk through a heap does.
// Their comparisons go either way equally often, so that a branch would be mispredicted.
bool ConvertSelects::isBisection(const Func &f, OpId op) const {
  const Op &def = f[op];
  if (def.opc != Opcode::Shl && def.opc != Opcode::LShr && def.opc != Opcode::AShr)
    return false;
  const OpId v = f.operand(op, 0), amount = f.operand(op, 1);
  return f[amount].opc == Opcode::ConstInt && f.constBits(amount) == 1 && f[v].block != BlockId::None &&
         li.loop_of[dt.number[f[v].block]] == li.loop_of[dt.number[def.block]];
}

// The depth of the value that a predicted branch chooses, if the more likely one is taken three times out of four.
static unsigned predictedDepth(unsigned a, unsigned b) { return (3 * std::max(a, b) + std::min(a, b) + 3) / 4; }

// Whether the loop with the blocks `body` gets shorter with branches in place of its selects. This is what LLVM's
// X86CmovConversion compares: the longest chain of dependent ops in the first round and the first two. LLVM asks that
// the chain grows by half as much from one round to the next, but that misses loops with another one inside.
bool ConvertSelects::isWorthIt(const Func &f) {
  Depth longest[2];
  in_cycle = 0;
  for (Depth &all : longest) {
    uint32_t num_selects = 0;
    for (BlockId b : body)
      for (OpId op : f.ops(b)) {
        const bool is_candidate = isCandidate(f, op);
        Depth d;
        for (OpId v : f.operands(op))
          if (!isConstant(f[v].opc)) {
            d.now = std::max(d.now, depths[v].now);
            d.predicted = std::max(d.predicted, depths[v].predicted);
            d.selects |= depths[v].selects;
          }
        if (is_candidate) {
          d.predicted = predictedDepth(depths[f.operand(op, 1)].predicted, depths[f.operand(op, 2)].predicted);
          const uint64_t bit = num_selects < 64 ? uint64_t(1) << num_selects : 0;
          ++num_selects;
          in_cycle |= depths[f.operand(op, 0)].selects & bit;
          d.selects |= bit;
        }
        const unsigned latency = latencyOf(f[op]);
        d.now += latency, d.predicted += latency;
        depths[op] = d;
        all.now = std::max(all.now, d.now), all.predicted = std::max(all.predicted, d.predicted);
      }
  }
  const unsigned first = longest[0].now - longest[0].predicted, both = longest[1].now - longest[1].predicted;
  if (both < min_gain || both < first || 8 * both < longest[both != first].now)
    return false;
  return both == first || 4 * (both - first) >= longest[1].now - longest[0].now;
}

// Whether waiting for the condition of the select `op` costs more than a branch that is mispredicted one time in four,
// also if that chooses the later value.
bool ConvertSelects::isLate(const Func &f, OpId op) const {
  const unsigned condition = depths[f.operand(op, 0)].now;
  const unsigned value = std::max(depths[f.operand(op, 1)].now, depths[f.operand(op, 2)].now);
  return condition > value && 4 * (condition - value) >= misprediction;
}

// Puts a branch in place of the selects `group`, which follow each other and have the same condition.
// A branch on poison is harmless here, as no later pass draws conclusions from it.
void ConvertSelects::convert(Func &f, std::span<const OpId> group) {
  const OpId condition = f.operand(group[0], 0);
  const uint32_t loc = f.attachments[group[0]].loc;
  const BlockId b = f[group[0]].block, rest = f.splitBlock(group[0]), other = f.addBlock();
  const OpId branch = f.create(Opcode::CondBr, void_type, 0, {&condition, 1});
  f.attachments[branch].loc = loc;
  f.append(b, branch);
  f.setSuccs(b, {rest, other});
  f.appendBr(other, loc, rest);
  const Edge to_rest[] = {{b, 0}, {other, 0}}, to_other = {b, 1};
  f.setPreds(other, {&to_other, 1});
  f.setPreds(rest, to_rest);
  for (OpId op : group) {
    const OpId phi = f.createPhi(f[op].type, 0, 2);
    f.attachments[phi].loc = loc;
    f.insertBefore(op, phi);
    f.initOperand(phi, 0, f.operand(op, 1));
    f.initOperand(phi, 1, f.operand(op, 2));
    f.replaceAllUses(op, phi);
    f.erase(op);
  }
}

void ConvertSelects::run(Func &f) {
  bool has_candidate = false;
  for (uint32_t b = 0; b != f.numBlocks() && !has_candidate; ++b)
    for (OpId op : f.ops(BlockId(b)))
      has_candidate |= isCandidate(f, op);
  if (!has_candidate)
    return;
  dt.compute(f);
  li.require(f, dt);
  // How many levels of loops are inside of each.
  Vec<uint32_t> height;
  height.assign(temp, li.loops.size(), 0);
  for (uint32_t i = 0; i != li.loops.size(); ++i)
    if (const uint32_t parent = li.loops[i].parent; parent != LoopInfo::none)
      height[parent] = std::max(height[parent], height[i] + 1);
  // The blocks of loops with at most one level inside, one loop after the other.
  struct Block {
    uint32_t loop, number;
    auto operator<=>(const Block &) const = default;
  };
  Vec<Block> blocks;
  for (uint32_t n = 0; n != dt.rpo.size(); ++n)
    for (uint32_t loop = li.loop_of[n]; loop != LoopInfo::none && height[loop] <= 1; loop = li.loops[loop].parent)
      blocks.push(temp, {loop, n});
  std::ranges::sort(blocks);
  depths.assign(temp, f.numOps(), {});
  Vec<OpId> chosen;
  for (const Block *from = blocks.begin(), *to; from != blocks.end(); from = to) {
    body.clear();
    for (to = from; to != blocks.end() && to->loop == from->loop; ++to)
      body.push(temp, dt.rpo[to->number]);
    const uint32_t num_chosen = chosen.size();
    bool is_bisection = false;
    for (BlockId b : body)
      for (OpId op : f.ops(b)) {
        is_bisection |= isBisection(f, op);
        if (isCandidate(f, op))
          chosen.push(temp, op);
      }
    if (is_bisection)
      chosen.shrink(num_chosen);
    if (chosen.size() == num_chosen)
      continue;
    uint32_t kept = num_chosen;
    if (isWorthIt(f))
      for (uint32_t i = num_chosen; i != chosen.size(); ++i)
        if (i - num_chosen < 64 && in_cycle >> (i - num_chosen) & 1 && isLate(f, chosen[i]) &&
            li.loop_of[dt.number[f[chosen[i]].block]] == from->loop)
          chosen[kept++] = chosen[i];
    chosen.shrink(kept);
    // What another loop uses of this one is there from the start.
    for (BlockId b : body)
      for (OpId op : f.ops(b))
        depths[op] = {};
  }
  // The branch also decides the selects next to it that have the same condition.
  Vec<OpId> group;
  for (OpId op : chosen)
    while (f[op].opc == Opcode::Select) {
      auto is_neighbour = [&](OpId v) {
        return v != OpId::None && isCandidate(f, v) && f.operand(v, 0) == f.operand(op, 0) &&
               !contains(group, f.operand(v, 1)) && !contains(group, f.operand(v, 2));
      };
      OpId first = op;
      while (is_neighbour(f.prev(first)))
        first = f.prev(first);
      for (; is_neighbour(first); first = f.next(first))
        group.push(temp, first);
      convert(f, group);
      group.clear();
    }
  if (!chosen.empty())
    dt.of = nullptr;
}
} // namespace lamvil
