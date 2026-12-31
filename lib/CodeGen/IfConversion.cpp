//===- IfConversion.cpp - Selects instead of branches ---------------------===//
#include "CodeGen/IfConversion.h"

namespace lamvil {
// Half of the cycles that a misprediction takes, and what the processor can issue in that time.
constexpr uint32_t max_delay = 8, max_ops = 30;

static uint32_t latency(Opcode opc) {
  switch (opc) {
  case Opcode::Phi:
  case Opcode::Trunc:
  case Opcode::ZExt:
  case Opcode::BitCast:
  case Opcode::PtrToInt:
  case Opcode::IntToPtr:
    return 0;
  case Opcode::FCmp:
    return 2;
  case Opcode::Mul:
  case Opcode::FAdd:
  case Opcode::FSub:
  case Opcode::FPToUI:
  case Opcode::FPToSI:
  case Opcode::UIToFP:
  case Opcode::SIToFP:
  case Opcode::FPTrunc:
  case Opcode::FPExt:
    return 3;
  case Opcode::Load:
  case Opcode::FMul:
    return 4;
  // By a constant.
  case Opcode::UDiv:
  case Opcode::URem:
    return 6;
  case Opcode::FDiv:
  case Opcode::FRem:
    return 10;
  default:
    return 1;
  }
}

// The depth of `op` where the ops of `b` run right behind those of `from`.
uint32_t IfConversion::depthIn(const Func &f, OpId op, BlockId b, BlockId from) const {
  return f[op].block == b || f[op].block == from ? depth[op] : 0;
}

void IfConversion::computeDepths(const Func &f, BlockId b, BlockId from) {
  for (OpId op : f.ops(b)) {
    uint32_t start = 0;
    if (f[op].opc != Opcode::Phi)
      for (OpId v : f.operands(op))
        start = std::max(start, depthIn(f, v, b, from));
    depth[op] = start + latency(f[op].opc);
  }
}

// Whether all ops of `b` but the stores at its end, which go to `stores`, can run where they did not before.
bool IfConversion::canSpeculate(const Func &f, BlockId b, Vec<OpId> &stores) {
  uint32_t num_ops = 0;
  for (OpId op : f.ops(b)) {
    if (op == f.last(b))
      break;
    if (f[op].opc == Opcode::Store && !(f[op].flags & Volatile))
      stores.push(temp, op);
    else if (f[op].opc == Opcode::Call || !isSpeculatable(f, m, op) || ++num_ops > max_ops)
      return false;
  }
  return true;
}

void IfConversion::convert(Func &f, BlockId b) {
  const OpId t = f.last(b);
  if (f[t].opc != Opcode::CondBr)
    return;
  // A branch that is predicted costs less than waiting for the condition. The limit is that of foldToSelect.
  if (const uint32_t p = f[t].extra; p && std::max(p, invertProbability(p)) > certain / 100 * 99)
    return;
  const BlockId way[2] = {f.succs(b)[0], f.succs(b)[1]};
  const OpId cond = f.operand(t, 0);
  // A condition from outside of the block may be the same each time.
  if (way[0] == way[1] || f[cond].block != b)
    return;
  auto next = [&](BlockId x) {
    return f.numPreds(x) == 1 && f[f.last(x)].opc == Opcode::Br ? f.succs(x)[0] : BlockId::None;
  };
  const BlockId after[2] = {next(way[0]), next(way[1])};
  const bool runs[2] = {after[0] == way[1] || (after[0] != BlockId::None && after[0] == after[1]),
                        after[1] == way[0] || (after[1] != BlockId::None && after[0] == after[1])};
  if (runs[0] == runs[1] && !runs[0])
    return;
  const BlockId s = runs[0] ? after[0] : after[1];
  if (s == b)
    return;

  Vec<OpId> stores[2];
  uint32_t index[2];
  for (uint32_t i = 0; i != 2; ++i) {
    if (runs[i] && !canSpeculate(f, way[i], stores[i]))
      return;
    index[i] = runs[i] ? f.predIndex(way[i], 0) : f.predIndex(b, i);
  }
  if (stores[0].size() != stores[1].size())
    return;

  computeDepths(f, b, b);
  uint32_t critical = 0;
  for (OpId op : f.ops(b))
    critical = std::max(critical, depth[op]);
  for (uint32_t i = 0; i != 2; ++i)
    if (runs[i])
      computeDepths(f, way[i], b);
  auto depth_of = [&](OpId x, OpId y) {
    return std::max({depthIn(f, x, way[0], b), depthIn(f, y, way[1], b), depth[cond]}) + 1;
  };
  auto can_select = [&](OpId x, OpId y) {
    const TypeKind kind = m.types[f[x].type].kind;
    return x == y || ((kind == TypeKind::Int || kind == TypeKind::Ptr || kind == TypeKind::Float) &&
                      f[x].type == f[y].type && depth_of(x, y) <= critical + max_delay);
  };
  for (uint32_t i = 0; i != stores[0].size(); ++i)
    if (OperandRange x = f.operands(stores[0][i]), y = f.operands(stores[1][i]);
        x[1] != y[1] || !can_select(x[0], y[0]))
      return;
  for (OpId op : f.phis(s))
    if (!can_select(f.operand(op, index[0]), f.operand(op, index[1])))
      return;

  auto select = [&](OpId x, OpId y, unsigned flags) {
    if (x == y)
      return x;
    depth.push(temp, depth_of(x, y));
    return f.insert(t, Opcode::Select, f[x].type, flags, {cond, x, y});
  };
  for (uint32_t i = 0; i != 2; ++i)
    if (runs[i])
      for (OpId op : f.ops(way[i]))
        if (op != f.last(way[i]) && f[op].opc != Opcode::Store)
          f.moveBefore(t, op);
  for (uint32_t i = 0; i != stores[0].size(); ++i) {
    const OpId op = stores[0][i], other = stores[1][i];
    f.setOperand(op, 0, select(f.operand(op, 0), f.operand(other, 0), 0));
    f[op].flags = std::min(f[op].flags, f[other].flags);
    if (f[op].extra != f[other].extra)
      f[op].extra = 0;
    if (f.attachments[op].meta != f.attachments[other].meta)
      f.attachments[op].meta = 0;
    f.moveBefore(t, op);
  }
  for (OpId op : f.phis(s))
    f.setOperand(op, index[0], select(f.operand(op, index[0]), f.operand(op, index[1]), f[op].flags));

  f.setPred(s, index[0], {b, 0});
  if (runs[1])
    f.removePred(s, index[1]);
  const uint32_t kept = 0, loc = f.attachments[t].loc;
  f.keepSuccs(b, {&kept, 1});
  for (uint32_t i = 0; i != 2; ++i)
    if (runs[i])
      f.eraseBlock(way[i]);
  f.erase(t);
  f.appendBr(b, loc);
  depth.push(temp, 0);
  if (f.numPreds(s) == 1) {
    for (OpId op : f.phis(s)) {
      f.replaceAllUses(op, f.operand(op, 0));
      f.erase(op);
    }
    f.mergeSuccessor(b);
  }
}

void IfConversion::run(Func &f) {
  temp.reset();
  depth = {};
  Vec<BlockId> rpo;
  computeRPO(f, temp, rpo);
  depth.assign(temp, f.numOps(), 0);
  // An inner branch comes before those around it.
  for (uint32_t i = rpo.size(); i--;)
    if (f.first(rpo[i]) != OpId::None)
      convert(f, rpo[i]);
}
} // namespace lamvil
