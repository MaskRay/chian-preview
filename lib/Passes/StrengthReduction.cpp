//===- StrengthReduction.cpp - Sums instead of products in loops ----------===//
#include "Passes/Passes.h"
#include "Passes/Simplify.h"
#include <algorithm>
#include <bit>

using namespace lamvil;

// Phis for one loop: more would go to the stack.
constexpr uint32_t max_sums = 10;
// Of the ops that compute a value from the counters.
constexpr uint32_t max_size = 32;

// Whether an index with this scale is multiplied, not shifted or added to itself. x86-64 cannot shift it by more than 3
// bits in an address.
static bool needsProduct(uint32_t scale, bool is_arm) {
  const uint32_t odd = scale >> std::countr_zero(scale);
  return (scale > 8 && !is_arm) || (odd != 1 && odd != 3 && odd != 5 && odd != 9);
}

// Whether `v` is linear in the counters of the loop, given that of its operands.
StrengthReduction::Value StrengthReduction::classify(const Func &f, OpId op) const {
  const Op &def = f[op];
  Value a, b;
  switch (def.opc) {
  case Opcode::SExt:
  case Opcode::Trunc:
    a = values[f.operand(op, 0)];
    if (!a.isLinear() || a.size == max_size || m.types[def.type].kind != TypeKind::Int ||
        !(def.opc == Opcode::SExt ? a.is_exact : def.flags & NSW))
      return {};
    return {a.size + 1, a.is_exact, a.has_product, a.has_rest};
  case Opcode::Add:
  case Opcode::Sub:
  case Opcode::Mul:
  case Opcode::Shl:
  case Opcode::GEP:
    a = values[f.operand(op, 0)], b = values[f.operand(op, 1)];
    break;
  default:
    return {};
  }
  auto is_usable = [&](OpId v, const Value &x) { return x.isLinear() || isInvariant(f, v); };
  if (!is_usable(f.operand(op, 0), a) || !is_usable(f.operand(op, 1), b) || a.size + b.size >= max_size ||
      (def.opc == Opcode::Mul && a.isLinear() && b.isLinear()) ||
      (def.opc == Opcode::Shl && !isConstant(f[f.operand(op, 1)].opc)) ||
      (def.opc != Opcode::GEP && m.types[def.type].kind != TypeKind::Int) ||
      (def.opc == Opcode::GEP && m.types[def.type].kind != TypeKind::Ptr))
    return {};
  if (!a.isLinear() && !b.isLinear())
    return {};
  const OpId other = f.operand(op, a.isLinear());
  const bool has_other = !a.isLinear() || !b.isLinear(), is_constant = isConstant(f[other].opc),
             is_product = def.opc == Opcode::Mul || def.opc == Opcode::Shl;
  Value x;
  x.size = a.size + b.size + 1;
  x.is_exact =
      def.opc != Opcode::GEP && (def.flags & NSW) && (!a.isLinear() || a.is_exact) && (!b.isLinear() || b.is_exact);
  x.has_product = a.has_product || b.has_product || (is_product && !is_constant);
  x.has_rest =
      a.has_rest || b.has_rest ||
      (has_other && !is_product && f[other].opc != Opcode::ConstInt && (def.opc != Opcode::GEP || a.isLinear()));
  // The other parts are for sums of one counter.
  if (x.has_product || (!has_other && a.counter != b.counter))
    return x;
  if (has_other && f[other].opc == Opcode::ConstInt)
    (a.isLinear() ? b : a).offset = f.constBits(other);
  x.counter = a.isLinear() ? a.counter : b.counter;
  if (def.opc == Opcode::Mul)
    x.factor = a.factor * b.offset + b.factor * a.offset, x.offset = a.offset * b.offset;
  else if (def.opc == Opcode::Shl)
    x.factor = a.factor << b.offset, x.offset = a.offset << b.offset;
  else {
    const uint64_t scale = def.opc == Opcode::GEP ? def.extra : def.opc == Opcode::Sub ? ~0ull : 1;
    x.factor = a.factor + b.factor * scale, x.offset = a.offset + b.offset * scale;
  }
  return x;
}

// Whether block `i` runs in all iterations but one: a counter is equal to what does not change only once. `last` is the
// block with the edge back.
bool StrengthReduction::runsOften(const Func &f, uint32_t i, uint32_t last) const {
  while (!dt.dominates(i, last)) {
    const BlockId b = dt.rpo[i];
    if (f.numPreds(b) != 1)
      return false;
    const BlockId p = f.preds(b)[0];
    const OpId branch = f.last(p);
    if (f[branch].opc != Opcode::CondBr)
      return false;
    const OpId cond = f.operand(branch, 0);
    if (f[cond].opc != Opcode::ICmp || getPred(f[cond]) != (f.succs(p)[0] == b ? Pred::NE : Pred::EQ))
      return false;
    const OpId x = f.operand(cond, 0), y = f.operand(cond, 1);
    if (!(values[x].counter != OpId::None && isInvariant(f, y)) &&
        !(values[y].counter != OpId::None && isInvariant(f, x)))
      return false;
    i = dt.number[p];
  }
  return true;
}

// The end of the ops that only compute one value from `v`; counts those that are no part of an address.
OpId StrengthReduction::climb(const Func &f, OpId v, uint32_t &num_ops) const {
  for (;;) {
    OpId only = OpId::None;
    for (UseRef u : f.uses(v)) {
      if (only != OpId::None)
        return v;
      only = u.user;
    }
    if (only == OpId::None || !values[only].isLinear() || f[only].opc == Opcode::Phi ||
        (f[only].opc == Opcode::GEP && isConstant(f[f.operand(only, 1)].opc)))
      return v;
    num_ops += f[only].opc != Opcode::GEP;
    v = only;
  }
}

// Adds the values that get a phi instead of `v`.
void StrengthReduction::choose(const Func &f, OpId v) {
  uint32_t num_ops = 0;
  v = climb(f, v, num_ops);
  // All the users can have phis of their own, if that is no more work.
  uint32_t num_users = 0;
  num_ops = 0;
  bool are_linear = true;
  for (UseRef u : f.uses(v)) {
    are_linear &= values[u.user].isLinear() && f[u.user].opc != Opcode::Phi &&
                  !(f[u.user].opc == Opcode::GEP && isConstant(f[f.operand(u.user, 1)].opc));
    if (!are_linear)
      break;
    ++num_users;
    num_ops += f[u.user].opc != Opcode::GEP;
    climb(f, u.user, num_ops);
  }
  if (are_linear && num_users <= num_ops + 1) {
    for (UseRef u : f.uses(v))
      choose(f, u.user);
    return;
  }
  if (!contains(chosen, v))
    chosen.push(temp, v);
}

// Appends an op to the preheader. Flags may not hold there.
OpId StrengthReduction::emit(Func &f, Opcode opc, TypeId type, std::initializer_list<OpId> operands, uint32_t extra) {
  OpId op = f.create(opc, type, 0, {operands.begin(), operands.size()}, extra);
  f.insertBefore(f.last(preheader), op);
  OpId known = simplify(f, m, op);
  for (uint32_t i = 0; known == OpId::None && i != emitted.size(); ++i)
    if (const Op &def = f[emitted[i]]; def.block == preheader && def.opc == opc && def.type == type &&
                                       def.extra == extra && std::ranges::equal(f.operands(emitted[i]), operands))
      known = emitted[i];
  if (known != OpId::None) {
    f.erase(op);
    return known;
  }
  return emitted.push(temp, op), op;
}

// `v`, exact as a signed number, in the type `t`.
OpId StrengthReduction::convert(Func &f, OpId v, TypeId t) {
  const TypeId from = f[v].type;
  if (from == t)
    return v;
  return emit(f, m.types[from].bits < m.types[t].bits ? Opcode::SExt : Opcode::Trunc, t, {v});
}

// A part of `v` as a value of type `t`, where None is 0. Start: the value in the first iteration. Step: what each
// iteration adds to it. Rest: the sum of what does not change and is no constant.
OpId StrengthReduction::evaluate(Func &f, OpId v, TypeId t, Part part) {
  if (!values[v].isLinear())
    return part == Step || (part == Rest && f[v].opc == Opcode::ConstInt) ? OpId::None : convert(f, v, t);
  const Op def = f[v];
  const OpId a = f.operand(v, 0);
  if (def.opc == Opcode::Phi) {
    const OpId next = f.operand(v, latch);
    return part == Rest ? OpId::None : convert(f, part == Step ? f.operand(next, 1) : f.operand(v, !latch), t);
  }
  if (def.opc == Opcode::SExt)
    return evaluate(f, a, t, part);
  if (def.opc == Opcode::Trunc) {
    OpId wide = evaluate(f, a, f[a].type, part);
    return wide == OpId::None ? wide : convert(f, wide, t);
  }
  const OpId b = f.operand(v, 1);
  if (def.opc == Opcode::Mul) {
    const bool is_first = values[a].isLinear();
    OpId x = evaluate(f, is_first ? a : b, t, part);
    return x == OpId::None ? x : emit(f, def.opc, t, {x, convert(f, is_first ? b : a, t)});
  }
  if (def.opc == Opcode::Shl) {
    OpId x = evaluate(f, a, t, part);
    return x == OpId::None ? x : emit(f, def.opc, t, {x, f.getConst(Opcode::ConstInt, t, f.constBits(b))});
  }
  const bool is_pointer = def.opc == Opcode::GEP;
  const TypeId word = is_pointer ? f[b].type : t;
  // Only a pointer that does not change is one here.
  const bool has_base = is_pointer && part != Step;
  OpId x = evaluate(f, a, is_pointer && !has_base ? word : t, part), y = evaluate(f, b, word, part);
  if (y == OpId::None)
    return x;
  if (has_base)
    return emit(f, def.opc, t, {x, y}, def.extra);
  if (is_pointer && def.extra != 1)
    y = emit(f, Opcode::Mul, word, {y, f.getConst(Opcode::ConstInt, word, def.extra)});
  if (x == OpId::None && def.opc != Opcode::Sub)
    return y;
  if (x == OpId::None)
    x = f.getConst(Opcode::ConstInt, t, 0);
  return emit(f, def.opc == Opcode::Sub ? def.opc : Opcode::Add, word, {x, y});
}

// Computes the address `v` as a sum of `rest`, the counter and a constant.
void StrengthReduction::split(Func &f, OpId v, OpId rest) {
  const Value x = values[v];
  const TypeId t = f[v].type;
  const OpId operands[] = {rest, x.counter};
  OpId address = f.create(Opcode::GEP, t, 0, operands, x.factor);
  f.insertBefore(v, address);
  f.attachments[address].loc = f.attachments[v].loc;
  if (x.offset) {
    const OpId parts[] = {address, f.getConst(Opcode::ConstInt, f[x.counter].type, x.offset)};
    address = f.create(Opcode::GEP, t, 0, parts, 1);
    f.insertBefore(v, address);
    f.attachments[address].loc = f.attachments[v].loc;
  }
  f.replaceAllUses(v, address);
  f.moveRecords(v, address);
  f.erase(v);
}

// Splits the addresses of the loop. What they begin with may go to the stack: loading it takes no longer than adding
// its parts in each iteration.
bool StrengthReduction::splitAddresses(Func &f) {
  rests.clear(), emitted.clear();
  for (OpId v : addresses)
    rests.push(temp, f.hasUses(v) ? evaluate(f, v, f[v].type, Rest) : OpId::None);
  bool changed = false;
  // The rests have no uses before, so nothing may be removed yet.
  for (uint32_t i = addresses.size(); i--;)
    if (rests[i] != OpId::None) {
      split(f, addresses[i], rests[i]);
      changed = true;
    }
  f.removeDead(m);
  for (uint32_t i = emitted.size(); i--;)
    if (f[emitted[i]].block == preheader && !f.hasUses(emitted[i]))
      f.erase(emitted[i]);
  return changed;
}

void StrengthReduction::reduce(Func &f, BlockId header, OpId v) {
  const TypeId t = f[v].type;
  const OpId start = evaluate(f, v, t, Start), step = evaluate(f, v, t, Step);
  if (step == OpId::None)
    return;
  const BlockId last = f.preds(header)[latch];
  OpId phi = f.createPhi(t, 0, 2);
  const OpId operands[] = {phi, step};
  const bool is_pointer = m.types[t].kind == TypeKind::Ptr;
  OpId next = f.create(is_pointer ? Opcode::GEP : Opcode::Add, t, 0, operands, is_pointer);
  f.initOperand(phi, !latch, start);
  f.initOperand(phi, latch, next);
  f.insertBefore(f.first(header), phi);
  f.insertBefore(f.last(last), next);
  f.attachments[phi].loc = f.attachments[next].loc = f.attachments[v].loc;
  f.replaceAllUses(v, phi);
  f.moveRecords(v, phi);
  f.erase(v);
}

// Compares the new value of a counter with a constant, not the old one, which can share its register then.
bool StrengthReduction::compareNext(Func &f, OpId phi) {
  const OpId next = f.operand(phi, latch), start = f.operand(phi, !latch), step = f.operand(next, 1);
  const BlockId last = f[next].block;
  const OpId branch = f.last(last);
  if (last != f.preds(f[phi].block)[latch] || f[branch].opc != Opcode::CondBr)
    return false;
  const OpId cond = f.operand(branch, 0);
  if (f[cond].opc != Opcode::ICmp || f[cond].block != last || !f.hasOneUse(cond) || f.operand(cond, 0) != phi ||
      f[start].opc != Opcode::ConstInt || f[step].opc != Opcode::ConstInt ||
      f[f.operand(cond, 1)].opc != Opcode::ConstInt)
    return false;
  // Far from where numbers wrap.
  const TypeId t = f[phi].type;
  const unsigned bits = m.types[t].bits;
  auto number = [&](OpId v) { return signExtend(f.constBits(v), bits); };
  const int64_t limit = 1ll << (std::min(bits, 62u) - 2), bound = number(f.operand(cond, 1));
  auto is_small = [&](int64_t v) { return v > -limit && v < limit; };
  if (bits < 8 || !is_small(number(start)) || !is_small(number(step)) || !is_small(bound))
    return false;
  // And the loop ends once the counter reaches the constant.
  const Pred p = f.succs(last)[0] == f[phi].block ? getPred(f[cond]) : invertPred(getPred(f[cond]));
  if (number(step) > 0 ? p != Pred::SLT && p != Pred::SLE : p != Pred::SGT && p != Pred::SGE)
    return false;
  const OpId operands[] = {next,
                           f.getConst(Opcode::ConstInt, t, uint64_t(bound + number(step)) & ~0ull >> (64 - bits))};
  const OpId compare = f.create(Opcode::ICmp, f[cond].type, f[cond].flags, operands);
  f.insertBefore(branch, compare);
  f.attachments[compare].loc = f.attachments[cond].loc;
  f.replaceAllUses(cond, compare);
  f.moveRecords(cond, compare);
  f.erase(cond);
  return true;
}

void StrengthReduction::findVariables(const Func &f, BlockId header) {
  counters.clear();
  pointers.clear();
  for (OpId phi : f.phis(header)) {
    const Op &def = f[f.operand(phi, latch)];
    const TypeInfo &type = m.types[f[phi].type];
    if ((def.opc != Opcode::Add && def.opc != Opcode::GEP) || f.operand(f.operand(phi, latch), 0) != phi)
      continue;
    OpId by = f.operand(f.operand(phi, latch), 1);
    if (f[by].opc != Opcode::ConstInt)
      continue;
    int64_t step = signExtend(f.constBits(by), m.types[f[by].type].bits);
    if (def.opc == Opcode::GEP)
      pointers.push(temp, {phi, int64_t(step * uint64_t(def.extra))});
    else if (type.kind == TypeKind::Int && (type.bits == 32 || type.bits == 64) && step)
      counters.push(temp, {phi, step});
  }
}

// `counter` with 64 bits. The low bits of the new one take its place, even if
// it overflows.
OpId StrengthReduction::widen(Func &f, Variable counter) {
  TypeId wide_type = m.getIntType(64);
  OpId phi = counter.phi, start = f.operand(phi, !latch);
  if (f[phi].type == wide_type)
    return phi;
  const OpId next = f.operand(phi, latch);
  const unsigned flags = f[next].flags & NSW;
  OpId wide = f.createPhi(wide_type, 0, 2);
  const OpId operands[] = {wide, f.getConst(Opcode::ConstInt, wide_type, counter.step)};
  OpId wide_next = f.create(Opcode::Add, wide_type, flags, operands);
  f.initOperand(wide, !latch, emit(f, Opcode::SExt, wide_type, {start}));
  f.initOperand(wide, latch, wide_next);
  f.insertBefore(phi, wide);
  f.insertBefore(next, wide_next);
  for (auto [narrow, now] : {std::pair(phi, wide), std::pair(next, wide_next)}) {
    OpId low = f.create(Opcode::Trunc, f[phi].type, flags, {&now, 1});
    f.attachments[now].loc = f.attachments[low].loc = f.attachments[narrow].loc;
    f.insertBefore(narrow == phi ? firstNonPhi(f, f[phi].block) : next, low);
    f.replaceAllUses(narrow, low);
    f.moveRecords(narrow, now);
  }
  f.erase(phi);
  f.erase(next);
  return wide;
}

bool StrengthReduction::eliminatePointers(Func &f, BlockId header) {
  findVariables(f, header);
  bool changed = false;
  for (Variable counter : counters) {
    OpId index = OpId::None;
    for (Variable &p : pointers) {
      uint64_t scale = 1;
      while (scale != 16 && scale * counter.step != uint64_t(p.step))
        scale *= 2;
      if (p.phi == OpId::None || scale == 16)
        continue;
      if (index == OpId::None)
        index = widen(f, counter);
      OpId zero = f.getConst(Opcode::ConstInt, f[index].type, 0);
      OpId back = emit(f, Opcode::Sub, f[index].type, {zero, f.operand(index, !latch)});
      const OpId operands[] = {emit(f, Opcode::GEP, f[p.phi].type, {f.operand(p.phi, !latch), back}, scale), index};
      OpId address = f.create(Opcode::GEP, f[p.phi].type, 0, operands, scale);
      f.attachments[address].loc = f.attachments[p.phi].loc;
      f.insertBefore(firstNonPhi(f, header), address);
      const OpId next = f.operand(p.phi, latch);
      f.replaceAllUses(p.phi, address);
      f.moveRecords(p.phi, address);
      f.erase(p.phi);
      if (!f.hasUses(next))
        f.erase(next);
      p.phi = OpId::None;
      changed = true;
    }
  }
  return changed;
}

// Computes a counter that only addresses use from another one with the same step. What their starts differ by can
// become a part of the addresses.
bool StrengthReduction::joinCounters(Func &f, BlockId header) {
  findVariables(f, header);
  bool changed = false;
  for (Variable &v : counters) {
    const OpId next = f.operand(v.phi, latch);
    bool is_index = f.hasOneUse(next);
    for (UseRef u : f.uses(v.phi))
      is_index &= u.user == next || (f[u.user].opc == Opcode::GEP && isInvariant(f, f.operand(u.user, 0)));
    if (!is_index)
      continue;
    for (Variable by : counters)
      if (by.phi != v.phi && by.phi != OpId::None && by.step == v.step && f[by.phi].type == f[v.phi].type) {
        const TypeId t = f[v.phi].type;
        const OpId operands[] = {by.phi,
                                 emit(f, Opcode::Sub, t, {f.operand(v.phi, !latch), f.operand(by.phi, !latch)})};
        const OpId sum = f.create(Opcode::Add, t, 0, operands);
        f.attachments[sum].loc = f.attachments[v.phi].loc;
        f.insertBefore(firstNonPhi(f, header), sum);
        f.replaceAllUses(v.phi, sum);
        f.moveRecords(v.phi, sum);
        f.erase(v.phi);
        f.erase(next);
        v.phi = OpId::None;
        changed = true;
        break;
      }
  }
  return changed;
}

bool StrengthReduction::run(Func &f) {
  dt.require(f);
  li.require(f, dt);
  bool changed = insertPreheaders(f, dt, li);
  is_outer.assign(temp, li.loops.size(), false);
  for (const LoopInfo::Loop &l : li.loops)
    if (l.parent != LoopInfo::none)
      is_outer[l.parent] = true;
  values.clear();
  for (loop = 0; loop != li.loops.size(); ++loop) {
    const uint32_t h = li.loops[loop].header;
    const BlockId header = dt.rpo[h];
    preheader = li.getPreheader(loop, f);
    if (preheader == BlockId::None || f.numPreds(header) != 2)
      continue;
    latch = f.preds(header)[0] == preheader;
    for (OpId phi : f.phis(header))
      if (const OpId next = f.operand(phi, latch);
          f[next].opc == Opcode::Add && f.operand(next, 0) == phi && m.types[f[phi].type].kind == TypeKind::Int)
        changed |= compareNext(f, phi);
    if (is_outer[loop])
      continue;
    emitted.clear();
    changed |= eliminatePointers(f, header);
    changed |= joinCounters(f, header);
    const uint32_t last = dt.number[f.preds(header)[latch]];
    while (values.size() != f.numOps())
      values.push(temp, {});
    products.clear();
    addresses.clear();
    linear.clear();
    for (OpId phi : f.phis(header)) {
      const OpId next = f.operand(phi, latch);
      if (m.types[f[phi].type].kind == TypeKind::Int && f[next].opc == Opcode::Add && f.operand(next, 0) == phi &&
          isInvariant(f, f.operand(next, 1)))
        setValue(phi, {1, bool(f[next].flags & NSW), false, false, phi, 1, 0});
    }
    for (uint32_t i = h; i <= last; ++i) {
      if (li.loop_of[i] != loop)
        continue;
      const bool runs_often = runsOften(f, i, last);
      for (OpId op : f.ops(dt.rpo[i])) {
        if (f[op].opc == Opcode::Phi)
          continue;
        if (Value x = classify(f, op); x.isLinear())
          setValue(op, x);
        const Value &x = values[op];
        if (!x.isLinear() || !runs_often)
          continue;
        if (x.has_product ? f[op].opc == Opcode::Mul
                          : f[op].opc == Opcode::GEP && values[f.operand(op, 1)].isLinear() &&
                                needsProduct(f[op].extra, m.target.isAArch64()))
          products.push(temp, op);
        if (f[op].opc == Opcode::GEP && x.has_rest && x.counter != OpId::None && x.factor <= 8 &&
            std::has_single_bit(x.factor))
          addresses.push(temp, op);
      }
    }
    chosen.clear();
    for (OpId v : products)
      choose(f, v);
    // One that is computed from others comes before them, which may be dead then.
    if (chosen.size() <= max_sums)
      for (uint32_t i = linear.size(); i--;)
        if (OpId v = linear[i]; contains(chosen, v) && f.hasUses(v)) {
          reduce(f, header, v);
          f.removeDead(m);
          changed = true;
        }
    changed |= splitAddresses(f);
    for (OpId v : linear)
      values[v] = {};
  }
  return changed;
}
