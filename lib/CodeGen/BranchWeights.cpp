//===- BranchWeights.cpp - How often branches are taken -------------------===//
#include "CodeGen/BranchWeights.h"
#include <optional>

using namespace lamvil;

// The edge from a block to one of these numbers is taken almost never.
constexpr uint32_t never = 1, always = 1 << 20;

// Whether `cond` is likely true or false: pointers are not null, numbers are
// neither 0 nor negative, and floating-point numbers differ.
static std::optional<bool> guess(const Func &f, const ModuleInfo &m, OpId cond) {
  const Op &def = f[cond];
  if (def.opc == Opcode::FCmp) {
    unsigned pred = def.flags >> PredShift;
    if (pred == OEQ || pred == UNO)
      return false;
    if (pred == UNE || pred == ORD)
      return true;
    return std::nullopt;
  }
  if (def.opc != Opcode::ICmp)
    return std::nullopt;
  Pred p = getPred(def);
  OpId l = f.operand(cond, 0), r = f.operand(cond, 1);
  const TypeInfo &type = m.types[f[l].type];
  if (type.kind == TypeKind::Ptr)
    return p == Pred::EQ ? std::optional(false) : p == Pred::NE ? std::optional(true) : std::nullopt;
  if (type.kind != TypeKind::Int || type.bits == 1 || f[r].opc != Opcode::ConstInt)
    return std::nullopt;
  int64_t c = signExtend(f.constBits(r), type.bits);
  // A test of bits says nothing.
  if (f[l].opc == Opcode::And)
    return std::nullopt;
  if (c == 0 && (p == Pred::EQ || p == Pred::SLT))
    return false;
  if (c == 0 && (p == Pred::NE || p == Pred::SGT))
    return true;
  if (c == -1 && (p == Pred::EQ || p == Pred::NE || p == Pred::SGT))
    return p != Pred::EQ;
  if (c == 1 && p == Pred::SLT)
    return false;
  return std::nullopt;
}

// Whether `v` is a negative number or ERR_PTR() of one.
static bool isErrorValue(const Func &f, const ModuleInfo &m, OpId v) {
  const Op &def = f[v];
  if (def.opc == Opcode::IntToPtr)
    return isErrorValue(f, m, f.operand(v, 0));
  const TypeInfo &type = m.types[def.type];
  return def.opc == Opcode::ConstInt && type.kind == TypeKind::Int && type.bits >= 16 &&
         signExtend(f.constBits(v), type.bits) < 0;
}

// Finds the blocks that return an error, and the edges on which a returned phi has one.
void BranchWeights::findErrors(const Func &f, const ModuleInfo &m) {
  returns_error.assign(rpo.size(), false);
  error_successor.assign(rpo.size(), BlockId::None);
  phis.clear();
  // A returned phi may have others as operands. A few are enough.
  auto add = [&](OpId v) {
    if (f[v].opc == Opcode::Phi && phis.size() < 8 && std::find(phis.begin(), phis.end(), v) == phis.end())
      phis.push(v);
  };
  for (uint32_t i = 0; i != rpo.size(); ++i)
    if (const OpId t = f.last(rpo[i]); f[t].opc == Opcode::Ret && f[t].numOperands()) {
      returns_error[i] = isErrorValue(f, m, f.operand(t, 0));
      add(f.operand(t, 0));
    }
  for (uint32_t n = 0; n != phis.size(); ++n) {
    const BlockId b = f[phis[n]].block;
    for (uint32_t j = 0; j != f[phis[n]].numOperands(); ++j) {
      const OpId v = f.operand(phis[n], j);
      add(v);
      if (const uint32_t p = number[f.preds(b)[j]]; p != ~0u && isErrorValue(f, m, v))
        error_successor[p] = b;
    }
  }
}

void BranchWeights::compute(const Func &f, const ModuleInfo &m) {
  rpo = Vec<BlockId>();
  temp.reset();
  computeRPO(f, temp, rpo);
  number.assign(f.numBlocks(), ~0u);
  for (uint32_t i = 0; i != rpo.size(); ++i)
    number[rpo[i]] = i;

  // The headers of the innermost loops around the blocks, by number. The inner
  // loops come first, and a block outside of them is in no loop yet.
  loop_of.assign(rpo.size(), ~0u);
  parent.assign(rpo.size(), ~0u);
  auto outermost = [&](uint32_t b) {
    uint32_t loop = loop_of[b];
    if (loop == ~0u)
      return loop;
    while (parent[loop] != ~0u)
      loop = parent[loop];
    return loop;
  };
  for (uint32_t h = rpo.size(); h--;) {
    worklist.clear();
    for (BlockId p : f.preds(rpo[h]))
      if (number[p] != ~0u && number[p] >= h)
        worklist.push(number[p]);
    if (worklist.empty())
      continue;
    bool is_known = loop_of[h] == h;
    assert(!is_known);
    (void)is_known;
    while (!worklist.empty()) {
      uint32_t b = worklist.pop(), loop = outermost(b);
      if (loop == h)
        continue;
      if (loop != ~0u)
        parent[loop] = h, b = loop;
      else
        loop_of[b] = h;
      if (b != h)
        for (BlockId p : f.preds(rpo[b]))
          // Blocks before the header are only there if the loop has two entries.
          if (number[p] != ~0u && number[p] >= h)
            worklist.push(number[p]);
    }
    loop_of[h] = h;
  }
  auto is_inside = [&](uint32_t b, uint32_t loop) {
    for (uint32_t i = loop_of[b]; i != ~0u; i = parent[i])
      if (i == loop)
        return true;
    return false;
  };

  findErrors(f, m);
  // Blocks from which the function does not go on.
  is_cold.assign(rpo.size(), false);
  first.assign(f.numBlocks(), 0);
  weights.clear();
  for (uint32_t i = rpo.size(); i--;) {
    BlockId b = rpo[i];
    OpId t = f.last(b);
    BlockRange succs = f.succs(b);
    first[b] = weights.size();
    if (succs.empty()) {
      is_cold[i] = f[t].opc == Opcode::Unreachable || f[t].opc == Opcode::Resume;
      continue;
    }
    auto cold = [&](BlockId s) { return number[s] > i && is_cold[number[s]]; };
    bool all_cold = true, any_cold = false;
    for (BlockId s : succs)
      all_cold &= cold(s), any_cold |= cold(s);
    is_cold[i] = all_cold;
    auto fails = [&](BlockId s) { return s == error_successor[i] || (number[s] > i && returns_error[number[s]]); };
    const bool may_fail = std::any_of(succs.begin(), succs.end(), fails);
    returns_error[i] = may_fail && std::all_of(succs.begin(), succs.end(), fails);
    std::optional<bool> guessed;
    if (f[t].opc == Opcode::CondBr)
      guessed = guess(f, m, f.operand(t, 0));
    uint32_t loop = loop_of[i], num_exits = 0;
    if (loop != ~0u)
      for (BlockId s : succs)
        num_exits += !is_inside(number[s], loop);
    bool leaves = num_exits && num_exits != succs.size();
    for (uint32_t j = 0; j != succs.size(); ++j) {
      uint32_t w = 16;
      if (f[t].opc == Opcode::Invoke)
        w = j ? never : always;
      else if (!all_cold && cold(succs[j]))
        w = never;
      else if (!all_cold && any_cold)
        w = always;
      else if (f[t].opc == Opcode::CondBr && f[t].extra)
        w = std::max((j ? invertProbability(f[t].extra) : f[t].extra) / (certain / always), 1u);
      else if (may_fail && !returns_error[i])
        w = fails(succs[j]) ? 1 : 31;
      else if (leaves)
        w = is_inside(number[succs[j]], loop) ? 124 : 4;
      else if (guessed)
        w = (j == 0) == *guessed ? 20 : 12;
      weights.push(w);
    }
  }
}
