//===- DeadStores.cpp - Remove stores that a later store overwrites -------===//
#include "Passes/OwnPasses.h"

namespace lamvil {
// Whether a later store writes all of `ref`, one of those in `later`.
static bool isOverwritten(std::span<const MemoryRef> later, const MemoryRef &ref) {
  return ref.size && std::ranges::any_of(later, [&](const MemoryRef &x) {
           return x.anchor == ref.anchor && x.offset <= ref.offset &&
                  ref.offset + int64_t(ref.size) <= x.offset + int64_t(x.size);
         });
}

// Returns how many bytes a store of the type writes, or 0 if that is not known: accessSize() can count padding, and a
// <3 x float>, which is TypeKind::Other, has 16 bytes but writes 12.
static uint64_t exactSize(const TypeInfo &type) {
  switch (type.kind) {
  case TypeKind::Int:
  case TypeKind::Float:
  case TypeKind::Ptr:
  case TypeKind::Vector:
    return type.accessSize();
  case TypeKind::WideInt:
    return (type.num_fields + 7) / 8;
  case TypeKind::X87:
    return 10;
  default:
    return 0;
  }
}

// The memory that `op` always writes. The size is 0 if it is not known or the access is volatile.
MemoryRef DeadStores::getWritten(const Func &f, OpId op) const {
  const Op &def = f[op];
  if (def.opc == Opcode::Store && !(def.flags & Volatile)) {
    // A load behind an earlier store of its own type may read that, whatever the type of this one is.
    return aa.getRef(f.operand(op, 1), exactSize(m.types[f[f.operand(op, 0)].type]), 0);
  }
  if (def.opc == Opcode::Call && isMemIntrinsic(m.calls[def.extra].kind))
    if (const OpId size = f.operand(op, 2); f[size].opc == Opcode::ConstInt && !f.constBits(f.operand(op, 3)))
      return aa.getRef(f.operand(op, 0), f.constBits(size), 0);
  return {};
}

// Starts with what each successor of `b` overwrites. One that was not visited is the start of a loop around `b`.
void DeadStores::joinSuccessors(const Func &f, BlockId b) {
  overwritten.clear();
  bool is_first = true;
  for (BlockId s : f.succs(b)) {
    const std::span<const MemoryRef> later = starts.slice(at_start[s]);
    if (is_first)
      overwritten.append(temp, later);
    else
      forget([&](const MemoryRef &x) { return !isOverwritten(later, x); });
    is_first = false;
  }
}

bool DeadStores::visit(Func &f, BlockId b) {
  bool changed = false;
  joinSuccessors(f, b);
  for (OpId op = f.last(b), prev; op != OpId::None; op = prev) {
    prev = f.prev(op);
    const Op &def = f[op];
    MemoryRef written = getWritten(f, op);
    if (written.size && isOverwritten(overwritten, written)) {
      recordLostStore(f, m, op);
      f.erase(op);
      changed = true;
      continue;
    }
    if (def.opc == Opcode::Load) {
      if (!overwritten.empty())
        forget([&, ref = aa.getRef(op)](const MemoryRef &x) { return aa.mayAlias(ref, x); });
    } else if (def.opc == Opcode::Call || def.opc == Opcode::Invoke) {
      const CallInfo &call = m.calls[def.extra];
      if (call.may_unwind || call.may_not_return || call.returns_twice)
        overwritten.clear();
      else if (call.kind != Intrinsic::Memset || !written.size)
        forget([&](const MemoryRef &x) { return aa.mayAccess(op, x); });
      // The source of memcpy() can also be the destination.
      if (written.size && call.kind != Intrinsic::Memset &&
          aa.mayAlias(aa.getRef(f.operand(op, 1), written.size, 0), written))
        written.size = 0;
    }
    if (written.size && overwritten.size() != max_stores)
      overwritten.push(temp, written);
  }
  // Leaves room for the stores of the blocks before.
  at_start[b] = starts.append(temp, overwritten.slice(0, std::min(overwritten.size(), max_stores / 2)));
  return changed;
}

// Sorts the ops with a pointer to the current object. Returns false if a pointer goes elsewhere.
bool DeadStores::findUses(const Func &f) {
  pointers.clear(), writers.clear(), users.clear(), captures.clear();
  auto add = [&](OpId op, Use use) {
    if (use_of[op] == Use::None)
      users.push(temp, op);
    use_of[op] = use;
  };
  pointers.push(temp, object);
  while (!pointers.empty())
    for (UseRef u : f.uses(pointers.pop())) {
      const Op &def = f[u.user];
      if (def.opc == Opcode::GEP) {
        pointers.push(temp, u.user);
      } else if (def.opc == Opcode::Load) {
        add(u.user, Use::Read);
      } else if (def.opc == Opcode::Store && u.n == 1) {
        if (def.flags & Volatile)
          add(u.user, Use::Read);
        else
          writers.push(temp, u.user);
      } else if (def.opc == Opcode::Call || def.opc == Opcode::Invoke || def.opc == Opcode::Store) {
        const CallInfo *call = def.opc == Opcode::Store ? nullptr : &m.calls[def.extra];
        const Intrinsic kind = call ? call->kind : Intrinsic::None;
        if (isLifetimeMarker(kind)) {
          add(u.user, Use::End);
        } else if (u.n == 0 && isMemIntrinsic(kind)) {
          if (f.constBits(f.operand(u.user, 3)))
            add(u.user, Use::Read);
          else
            writers.push(temp, u.user);
        } else {
          add(u.user, Use::Read);
          if (!call || call->mayCapture(u.n))
            captures.push(temp, u.user);
        }
      } else if (def.opc != Opcode::ICmp) {
        return false;
      }
    }
  return true;
}

// Whether something may read the current object after `writer`, before its lifetime ends. Not in the block of
// `writer` and only from its successor `to` on, if that is given.
bool DeadStores::isReadAfter(const Func &f, OpId writer, bool is_captured, BlockId to) {
  bool is_read = false;
  // Looks at the ops from `op` on. Returns whether the walk ends there.
  auto scan = [&](OpId op) {
    for (; op != OpId::None; op = f.next(op)) {
      const Op &def = f[op];
      is_read = use_of[op] == Use::Read ||
                (is_captured && use_of[op] == Use::None &&
                 (def.opc == Opcode::Load
                      ? aa.mayAlias(aa.getRef(op), aa.getRef(object, 0, 0))
                      : (def.opc == Opcode::Call || def.opc == Opcode::Invoke) && m.calls[def.extra].reads));
      if (is_read || use_of[op] == Use::End)
        return true;
    }
    return false;
  };
  worklist.clear();
  auto push = [&](BlockId b) {
    if (!(marks[b] & Visited)) {
      marks[b] |= Visited;
      worklist.push(temp, b);
    }
  };
  if (to != BlockId::None)
    push(to);
  else if (!scan(f.next(writer)))
    for (BlockId b : f.succs(f[writer].block))
      push(b);
  for (uint32_t i = 0; i != worklist.size() && !is_read; ++i) {
    if (i == max_visited)
      is_read = true;
    else if ((!(marks[worklist[i]] & HasUse) && !is_captured) || !scan(f.first(worklist[i])))
      for (BlockId b : f.succs(worklist[i]))
        push(b);
  }
  for (BlockId b : worklist)
    marks[b] &= ~Visited;
  return is_read;
}

// Whether an op that gives the address of the current object away may run before `writer`. Then others may read it.
bool DeadStores::isAfterCapture(const Func &f, OpId writer) const {
  if (marks[f[writer].block] & AfterCapture)
    return true;
  for (OpId op : captures)
    if (f[op].block == f[writer].block)
      for (OpId next = op; next != OpId::None; next = f.next(next))
        if (next == writer)
          return true;
  return false;
}

// Moves `store` to the only successor in which the object is read.
bool DeadStores::sink(Func &f, OpId store) {
  const BlockId from = f[store].block;
  for (OpId op = f.next(store); op != OpId::None; op = f.next(op))
    if (use_of[op] != Use::None || contains(writers, op))
      return false;
  BlockId to = BlockId::None;
  for (BlockId b : f.succs(from))
    if (isReadAfter(f, store, false, b)) {
      if (to != BlockId::None || f.numPreds(b) != 1 || f[firstNonPhi(f, b)].opc == Opcode::LandingPad)
        return false;
      to = b;
    }
  if (f.numSuccs(from) < 2 || to == BlockId::None)
    return false;
  recordLostStore(f, m, store);
  f.moveBefore(firstNonPhi(f, to), store);
  return true;
}

bool DeadStores::removeUnread(Func &f) {
  bool changed = false;
  if (findUses(f) && !writers.empty() && writers.size() <= max_writers) {
    marks.assign(temp, f.numBlocks(), 0);
    for (OpId op : users)
      marks[f[op].block] |= HasUse;
    worklist.clear();
    for (OpId op : captures)
      worklist.push(temp, f[op].block);
    while (!worklist.empty())
      for (BlockId s : f.succs(worklist.pop()))
        if (!(marks[s] & AfterCapture)) {
          marks[s] |= AfterCapture;
          worklist.push(temp, s);
        }
    for (OpId op : writers) {
      const bool is_captured = isAfterCapture(f, op);
      if (isReadAfter(f, op, is_captured, BlockId::None)) {
        changed |= !is_captured && f[op].opc == Opcode::Store && sink(f, op);
        continue;
      }
      recordLostStore(f, m, op);
      f.erase(op);
      changed = true;
    }
  }
  for (OpId op : users)
    use_of[op] = Use::None;
  return changed;
}

bool DeadStores::run(Func &f) {
  aa.init(f);
  bool changed = false, returns_twice = false;
  Vec<OpId> objects;
  dt.require(f);
  at_start.assign(temp, f.numBlocks(), {});
  for (uint32_t i = dt.rpo.size(); i--;)
    changed |= visit(f, dt.rpo[i]);
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op : f.ops(BlockId(b)))
      if (f[op].opc == Opcode::Alloca) {
        objects.push(temp, op);
      } else if (f[op].opc == Opcode::Call || f[op].opc == Opcode::Invoke) {
        returns_twice |= m.calls[f[op].extra].returns_twice;
      }
  if (!returns_twice && !objects.empty()) {
    use_of.assign(temp, f.numOps(), Use::None);
    for (OpId op : objects) {
      object = op;
      changed |= removeUnread(f);
    }
  }
  if (changed)
    f.removeDead(m);
  return changed;
}
} // namespace lamvil
