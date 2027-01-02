//===- LowerCalls.cpp - Expand calls after the last pass ------------------===//
#include "Passes/OwnPasses.h"
#include "Passes/Simplify.h"
#include "Support/Containers.h"

namespace lamvil {
// sqrt(x) becomes the instruction. Only if its result is a NaN, the library is
// called, which sets errno.
void LowerCalls::expandSqrt(Func &f, OpId call) {
  const TypeId type = f[call].type, pointer = f[f.operands(call).back()].type;
  const uint32_t loc = f.attachments[call].loc;
  CallInfo info;
  info.kind = Intrinsic::Sqrt;
  info.reads = info.writes = info.writes_hidden = info.may_not_return = info.may_unwind = info.may_free = false;
  info.speculatable = info.is_intrinsic = true;
  BlockId b = f[call].block, rest = f.splitBlock(call), slow = f.addBlock();
  auto add = [&](BlockId to, Opcode opc, TypeId t, unsigned flags, std::initializer_list<OpId> operands,
                 uint32_t extra = 0) {
    OpId op = f.create(opc, t, flags, {operands.begin(), operands.size()}, extra);
    f.attachments[op].loc = loc;
    f.append(to, op);
    return op;
  };
  OpId poison = f.getConst(Opcode::ConstPoison, pointer, 0);
  OpId fast = add(b, Opcode::Call, type, 0, {f.operand(call, 0), poison}, m.getCreatedCall(info));
  OpId is_number = add(b, Opcode::FCmp, m.getIntType(1), ORD << PredShift, {fast, fast});
  add(b, Opcode::CondBr, void_type, 0, {is_number}, toProbability(2000, 1));
  OpId phi = f.createPhi(type, 0, 2);
  f.attachments[phi].loc = loc;
  f.replaceAllUses(call, phi);
  f.insertBefore(call, phi);
  f.moveBefore(add(slow, Opcode::Br, void_type, 0, {}), call);
  f.initOperand(phi, 0, fast);
  f.initOperand(phi, 1, call);
  const BlockId targets[] = {rest, slow};
  const Edge to_rest[] = {{b, 0}, {slow, 0}}, to_slow = {b, 1};
  f.setSuccs(b, targets);
  f.setSuccs(slow, {&rest, 1});
  f.setPreds(slow, {&to_slow, 1});
  f.setPreds(rest, to_rest);
}

// Marks the calls that cannot reach an alloca. None in a function that calls setjmp: longjmp returns to its frame, which
// a tail call has left.
void LowerCalls::markTailCalls(Func &f) {
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (const OpId op : f.ops(BlockId(b)))
      if (isCall(f[op].opc) && m.calls[f[op].extra].returns_twice)
        return;
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op = f.first(BlockId(b)); op != OpId::None; op = f.next(op))
      if (f[op].opc == Opcode::Call)
        f[op].flags |= Tail;
      else if (f[op].opc == Opcode::Alloca)
        worklist.push(temp, op);
  if (worklist.empty())
    return;
  is_visited.assign(temp, f.numOps(), false);
  has_escaped.assign(temp, f.numBlocks(), false);
  auto visit = [&](OpId v) {
    if (!is_visited[v])
      is_visited[v] = true, worklist.push(temp, v);
  };
  auto escape = [&](BlockId b) {
    if (!has_escaped[b])
      has_escaped[b] = true, escapes.push(temp, b);
  };
  while (!worklist.empty())
    for (UseRef u : f.uses(worklist.pop())) {
      const Op &user = f[u.user];
      switch (user.opc) {
      case Opcode::Load:
      case Opcode::ICmp:
        break;
      case Opcode::Store:
        if (u.n == 0)
          escape(user.block);
        break;
      case Opcode::GEP:
      case Opcode::Phi:
      case Opcode::Select:
        visit(u.user);
        break;
      case Opcode::Call:
      case Opcode::Invoke:
        if (user.opc == Opcode::Call)
          f[u.user].flags &= ~Tail;
        if (!m.calls[user.extra].mayCapture(u.n))
          break;
        [[fallthrough]];
      default:
        escape(user.block);
      }
    }
  while (!escapes.empty()) {
    BlockId b = escapes.pop();
    for (OpId op : f.ops(b))
      if (f[op].opc == Opcode::Call)
        f[op].flags &= ~Tail;
    for (BlockId s : f.succs(b))
      escape(s);
  }
}

// Whether `op` can become a jump if a return of its result follows. The code
// generator checks what depends on the convention.
bool LowerCalls::isTailCall(const Func &f, OpId op) const {
  const Op &def = f[op];
  if (def.opc != Opcode::Call || !(def.flags & Tail))
    return false;
  const CallInfo &call = m.calls[def.extra];
  const ABIInfo &abi = m.abis[call.abi];
  // With more arguments than registers, some are on the stack.
  if (call.is_intrinsic || call.no_tail || def.numOperands() > 7)
    return false;
  for (const ParamInfo &p : m.params.slice(abi.first_param, abi.num_params))
    if (p.is_byval || p.is_sret)
      return false;
  return true;
}

// If `b` only returns, its predecessors that end with a tail call return
// themselves.
bool LowerCalls::splitReturn(Func &f, BlockId b) {
  auto is_end = [&](OpId op) {
    return f[op].opc == Opcode::Call && m.calls[f[op].extra].kind == Intrinsic::LifetimeEnd;
  };
  OpId ret = f.last(b), op = firstNonPhi(f, b);
  while (is_end(op))
    op = f.next(op);
  if (f[op].opc != Opcode::Ret)
    return false;
  OpId value = f[ret].numOperands() ? f.operand(ret, 0) : OpId::None;
  bool changed = false;
  for (uint32_t i = f.numPreds(b); i--;) {
    BlockId p = f.preds(b)[i];
    OpId br = f.last(p), call = f.prev(br);
    while (call != OpId::None && is_end(call))
      call = f.prev(call);
    if (f[br].opc != Opcode::Br || call == OpId::None || !isTailCall(f, call))
      continue;
    OpId result = value;
    if (value != OpId::None && f[value].opc == Opcode::Phi && f[value].block == b)
      result = f.operand(value, i);
    if (result != OpId::None && result != call)
      continue;
    OpId copy = f.create(Opcode::Ret, void_type, f[ret].flags, {&result, result != OpId::None});
    f.attachments[copy] = f.attachments[ret];
    f.erase(br);
    f.append(p, copy);
    f.setSuccs(p, {});
    f.removePred(b, i);
    changed = true;
  }
  return changed;
}

// Replaces `op` by `v`, and then its users that simplify.
static void replaceByConstant(Func &f, const ModuleInfo &m, OpId op, OpId v) {
  SmallVector<OpId, 8> worklist;
  auto replace = [&](OpId old, OpId known) {
    for (UseRef u : f.uses(old))
      if (const Opcode opc = f[u.user].opc; opc != Opcode::Phi && opc != Opcode::Call)
        worklist.push_back(u.user);
    f.replaceAllUses(old, known);
    f.erase(old);
  };
  replace(op, v);
  while (!worklist.empty()) {
    const OpId user = worklist.pop_back_val();
    // It is in the list once for each operand.
    if (f[user].opc == Opcode::Dead)
      continue;
    if (const OpId same = simplify(f, m, user); same != OpId::None && same != user)
      replace(user, same);
  }
}

bool resolveObjectSizes(Func &f, const ModuleInfo &m, bool is_early, bool keeps_arguments) {
  Vec<OpId> sizes;
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op = f.first(BlockId(b)); op != OpId::None; op = f.next(op))
      if (f[op].opc == Opcode::Call && m.calls[f[op].extra].kind == Intrinsic::ObjectSize)
        sizes.push(f.temp(), op);
  bool changed = false;
  for (OpId op : sizes) {
    OpId v = simplify(f, m, op), object = f.operand(op, 0);
    while (f[object].opc == Opcode::GEP)
      object = f.operand(object, 0);
    if (v == OpId::None && ((is_early && (f[object].opc == Opcode::Load || f[object].opc == Opcode::Phi)) ||
                            (keeps_arguments && f[object].opc == Opcode::Arg)))
      continue;
    // __builtin_dynamic_object_size
    if (v == OpId::None && f.constBits(f.operand(op, 3)))
      v = emitObjectSize(f, m, op);
    if (v == OpId::None)
      v = f.getConst(Opcode::ConstInt, f[op].type, f.constBits(f.operand(op, 1)) ? 0 : ~0ull);
    replaceByConstant(f, m, op, v);
    changed = true;
  }
  return changed;
}

bool LowerCalls::run(Func &f, const FunctionInfo &info, bool optimizes) {
  is_constant.clear();
  sqrts.clear();
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op = f.first(BlockId(b)); op != OpId::None; op = f.next(op)) {
      if (f[op].opc != Opcode::Call)
        continue;
      const CallInfo &info = m.calls[f[op].extra];
      if (info.kind == Intrinsic::IsConstant)
        is_constant.push(temp, op);
      const Op &callee = f[f.operands(op).back()];
      if (info.writes_only_errno && callee.opc == Opcode::ConstSymbol && f.hasUses(op) &&
          m.types[f[op].type].kind == TypeKind::Float &&
          (m.symbols[callee.extra].name == "sqrt" || m.symbols[callee.extra].name == "sqrtf"))
        sqrts.push(temp, op);
    }
  // Whatever is no constant by now is none.
  for (OpId op : is_constant) {
    const OpId known = f.getConst(Opcode::ConstInt, f[op].type, 0);
    if (optimizes) {
      // A branch to a function that does not exist, as of BUILD_BUG_ON of the Linux kernel, has to go.
      replaceByConstant(f, m, op, known);
    } else {
      f.replaceAllUses(op, known);
      f.erase(op);
    }
  }
  bool changed = !is_constant.empty();
  if (!optimizes)
    return changed;
  for (OpId op : sqrts)
    expandSqrt(f, op);
  markTailCalls(f);
  const ABIInfo &abi = m.abis[info.abi];
  bool is_sret = abi.num_params && m.params[abi.first_param].is_sret;
  for (uint32_t b = 0, i = f.numBlocks(); b != i && !info.no_tail_calls && !is_sret; ++b)
    if (f.numPreds(BlockId(b)))
      changed |= splitReturn(f, BlockId(b));
  return changed;
}
} // namespace lamvil
