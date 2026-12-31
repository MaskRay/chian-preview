//===- Reassociate.cpp - Shorten chains of dependent operations -----------===//
#include "Passes/OwnPasses.h"

namespace lamvil {
static uint32_t latency(Opcode opc) {
  return opc == Opcode::Load ? 4 : opc == Opcode::Mul || (opc >= Opcode::FAdd && opc <= Opcode::FRem) ? 3 : 1;
}

// Whether `op` is an inner operation of a chain.
bool Reassociate::isLink(const Func &f, OpId op) const {
  if (!f.hasOneUse(op))
    return false;
  const Op &user = f[(*f.uses(op).begin()).user];
  if (f[op].opc != user.opc || f[op].block != user.block)
    return false;
  // A rotation stays together.
  const Opcode a = f[f.operand(op, 0)].opc, b = f[f.operand(op, 1)].opc;
  return !(a == Opcode::Shl && b == Opcode::LShr) && !(a == Opcode::LShr && b == Opcode::Shl);
}

uint32_t Reassociate::depthOf(const Func &f, OpId op, OpId user) const {
  return f[op].block == f[user].block ? depth[op] : 0;
}

bool Reassociate::reorder(Func &f, OpId root) {
  const Opcode opc = f[root].opc;
  leaves.clear();
  leaves.append(temp, f.operands(root));
  for (uint32_t i = 0; i != leaves.size();)
    if (leaves.size() < max_leaves && isLink(f, leaves[i])) {
      leaves.push(temp, f.operand(leaves[i], 1));
      leaves[i] = f.operand(leaves[i], 0);
    } else {
      ++i;
    }
  if (leaves.size() == 2)
    return false;
  // Joins the two that are ready first, until one is left.
  auto join = [&](auto create) {
    queue.clear();
    for (OpId x : leaves)
      queue.push(temp, {depthOf(f, x, root), x});
    // The number of a constant depends on -g: a record of a variable may have created it.
    std::ranges::stable_sort(queue, {}, [&](Ready x) {
      const bool is_const = isConstant(f[x.op].opc);
      return std::tuple(x.depth, is_const, is_const ? OpId(0) : x.op);
    });
    for (uint32_t i = 0; i + 1 != queue.size(); i += 2) {
      const Ready x = queue[i], y = queue[i + 1];
      queue.push(temp, {y.depth + latency(opc), create(x.op, y.op)});
      for (uint32_t k = queue.size() - 1; k != i + 2 && queue[k - 1].depth > queue[k].depth; --k)
        std::swap(queue[k - 1], queue[k]);
    }
    return queue[queue.size() - 1];
  };
  if (join([](OpId, OpId) { return OpId::None; }).depth >= depth[root])
    return false;
  const auto [end, v] = join([&](OpId x, OpId y) {
    // A constant is the second operand.
    if (isConstant(f[x].opc))
      std::swap(x, y);
    return f.insert(root, opc, f[root].type, 0, {x, y});
  });
  depth.extend(temp, f.numOps() - depth.size());
  depth[v] = end;
  f.replaceAllUses(root, v);
  eraseWithOperands(f, m, root);
  return true;
}

void Reassociate::findDepth(const Func &f, OpId op, bool is_loop) {
  const Op &def = f[op];
  uint32_t start = 0;
  bool is_fixed = true;
  for (OpId x : f.operands(op)) {
    start = std::max(start, depthOf(f, x, op));
    is_fixed &= f[x].block != def.block;
  }
  // LICM leaves a load from a fixed address in a loop that stores there.
  depth[op] = is_loop && is_fixed && def.opc == Opcode::Load ? late : start + latency(def.opc);
}

bool Reassociate::run(Func &f) {
  bool changed = false;
  depth.assign(temp, f.numOps(), 0);
  for (uint32_t i = 0; i != f.numBlocks(); ++i) {
    const BlockId b = BlockId(i);
    const bool is_loop = contains(f.succs(b), b);
    if (is_loop) {
      for (OpId op : f.ops(b))
        if (f[op].opc != Opcode::Phi)
          findDepth(f, op, true);
      // The previous iteration has the next value of a counter early, others late.
      for (OpId op : f.ops(b)) {
        if (f[op].opc != Opcode::Phi)
          break;
        const OpId next = f.operand(op, f.preds(b)[0] != b);
        depth[op] = depthOf(f, next, op) > 3 ? late : 0;
      }
    }
    for (OpId op : f.ops(b)) {
      const Op &def = f[op];
      if (def.opc == Opcode::Phi)
        continue;
      findDepth(f, op, is_loop);
      const bool is_associative = def.opc == Opcode::Add || def.opc == Opcode::Mul || def.opc == Opcode::And ||
                                  def.opc == Opcode::Or || def.opc == Opcode::Xor;
      if (is_associative && m.types[def.type].kind == TypeKind::Int && !isLink(f, op))
        changed |= reorder(f, op);
    }
  }
  return changed;
}
} // namespace lamvil
