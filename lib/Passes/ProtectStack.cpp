//===- ProtectStack.cpp - Guard values below return addresses -------------===//
#include "Passes/OwnPasses.h"
#include <algorithm>

namespace lamvil {
static bool hasKnownSize(const Func &f, OpId slot) {
  return !f[slot].numOperands() || f[f.operand(slot, 0)].opc == Opcode::ConstInt;
}

// Whether something may access memory outside of the slot: a callee, or an access at an offset that is not known.
bool ProtectStack::mayOverflow(const Func &f, OpId slot) {
  if (!hasKnownSize(f, slot))
    return true;
  const Op &def = f[slot];
  const uint64_t size = (def.numOperands() ? f.constBits(f.operand(slot, 0)) : 1) * m.types[TypeId(def.extra)].size;
  worklist.clear();
  worklist.push(temp, {slot, 0});
  while (!worklist.empty()) {
    const auto [address, offset] = worklist.pop();
    for (UseRef u : f.uses(address)) {
      const Op &user = f[u.user];
      switch (user.opc) {
      case Opcode::ICmp:
        break;
      case Opcode::Load:
      case Opcode::Store: {
        const TypeId type = user.opc == Opcode::Load ? user.type : f[f.operand(u.user, 0)].type;
        const uint64_t accessed = m.types[type].size;
        if ((user.opc == Opcode::Store && u.n == 0) || accessed > size || offset > size - accessed)
          return true;
        break;
      }
      case Opcode::GEP: {
        const OpId index = f.operand(u.user, 1);
        if (u.n != 0 || user.numOperands() != 2 || f[index].opc != Opcode::ConstInt)
          return true;
        worklist.push(temp, {u.user, offset + f.constBits(index) * user.extra});
        break;
      }
      case Opcode::Call:
        if (isLifetimeMarker(m.calls[user.extra].kind))
          break;
        return true;
      default:
        return true;
      }
    }
  }
  return false;
}

// Collects the ops in front of which the function has to check: returns, the calls that must become jumps, and what
// unwinds the frame.
void ProtectStack::findExits(const Func &f) {
  auto is_unreachable = [&](OpId op) { return op != OpId::None && f[op].opc == Opcode::Unreachable; };
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op = f.first(BlockId(b)); op != OpId::None; op = f.next(op)) {
      const Op &def = f[op];
      if (def.opc == Opcode::Ret) {
        const OpId call = f.prev(op);
        const bool is_jump = call != OpId::None && f[call].opc == Opcode::Call && m.calls[f[call].extra].must_tail;
        exits.push(temp, is_jump ? call : op);
      } else if (def.opc == Opcode::Resume) {
        exits.push(temp, op);
      } else if (def.opc == Opcode::Call || def.opc == Opcode::Invoke) {
        const OpId next = def.opc == Opcode::Call ? f.next(op) : f.first(f.succs(BlockId(b))[0]);
        if (m.calls[def.extra].may_unwind && is_unreachable(next))
          exits.push(temp, op);
      }
    }
}

OpId ProtectStack::readGuard(Func &f, OpId before) {
  if (m.guard_segment == Segment::None)
    return f.insert(before, Opcode::Load, pointer, Volatile | 3,
                    {f.getConst(Opcode::ConstSymbol, pointer, uint64_t(m.stack_guard) << 32)});
  CallInfo info;
  info.kind = Intrinsic::StackGuard;
  info.is_intrinsic = true;
  info.may_not_return = info.may_unwind = info.may_free = false;
  return f.insert(before, Opcode::Call, pointer, 0, {f.getConst(Opcode::ConstPoison, pointer, 0)},
                  m.getCreatedCall(info));
}

bool ProtectStack::run(Func &f, StackProtector kind) {
  bool is_protected = kind == StackProtector::All;
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op : f.ops(BlockId(b)))
      if (f[op].opc == Opcode::Alloca && mayOverflow(f, op)) {
        is_protected = true;
        f[op].flags |= f[op].numOperands() ? HasArray | MayOverflow : MayOverflow;
        if (b == 0 && hasKnownSize(f, op))
          slots.push(temp, op);
      }
  if (is_protected)
    findExits(f);
  if (exits.empty())
    return false;
  while (m.types[pointer].kind != TypeKind::Ptr)
    pointer = TypeId(uint32_t(pointer) + 1);

  // The direct generator gives the first slots the highest addresses.
  const BlockId entry{};
  std::stable_sort(slots.begin(), slots.end(), [&](OpId a, OpId b) { return rankOfSlot(f[a]) < rankOfSlot(f[b]); });
  for (OpId slot : slots)
    if (const OpId first = f.first(entry); first != slot)
      f.moveBefore(first, slot);
  const OpId slot = f.insert(f.first(entry), Opcode::Alloca, pointer, AtTop | 3, {}, uint32_t(pointer));
  OpId body = f.next(slot);
  while (f[body].opc == Opcode::Alloca)
    body = f.next(body);
  const OpId guard = readGuard(f, body);
  const OpId store = f.insert(body, Opcode::Store, void_type, Volatile | 3, {guard, slot});
  for (OpId op : {slot, guard, store})
    f.attachments[op].loc = 0;

  const BlockId fail = f.addBlock();
  Vec<Edge> failures;
  for (OpId exit : exits) {
    const OpId value = readGuard(f, exit);
    // Not volatile, so that the comparison can read it. No later pass takes the stored value instead.
    const OpId kept = f.insert(exit, Opcode::Load, pointer, 3, {slot});
    const OpId is_same = f.insert(exit, Opcode::ICmp, m.getIntType(1), predFlags(Pred::EQ), {value, kept});
    const uint32_t loc = f.attachments[exit].loc;
    const BlockId b = f[exit].block, rest = f.splitBlock(exit);
    const OpId branch = f.create(Opcode::CondBr, void_type, 0, {&is_same, 1}, toProbability(2000, 1));
    f.attachments[branch].loc = loc;
    f.append(b, branch);
    f.setSuccs(b, {rest, fail});
    f.setPreds(rest, {{b, 0}});
    failures.push(temp, {b, 1});
  }
  f.setPreds(fail, failures);
  CallInfo info;
  info.signature = info.abi = 0;
  info.callee = m.stack_check_fail;
  info.may_unwind = false;
  const OpId callee = f.getConst(Opcode::ConstSymbol, pointer, uint64_t(m.stack_check_fail) << 32);
  f.append(fail, f.create(Opcode::Call, void_type, 0, {&callee, 1}, m.getCreatedCall(info)));
  f.append(fail, f.create(Opcode::Unreachable, void_type, 0, {}));
  return true;
}
} // namespace lamvil
