//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation: the driver, and the register that a loop header shares
// with the value its back edge carries.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocImpl.h"

namespace lamvil::mir {
// The classes that reads ask for; false if one of them is tied or fixed.
static bool untiedReadClasses(ArrayRef<Operand *> reads, SmallVectorImpl<unsigned> &classes) {
  for (Operand *use : reads) {
    if (use->c.kind != Constraint::RegClass || use->c.tied_to >= 0)
      return false;
    classes.push_back(use->c.reg_class);
  }
  return true;
}

// Let an argument that only the header reads and the value its back edges
// carry, which is defined behind its last read, share a register nothing
// else in the header uses: that saves the copy on the back edge for one on
// the entry.
void Allocator::coalesceHeaderRegisters(RegAllocState &s, Block &b) {
  const Loop *l = getLoop(b);
  if (l->depth == 0 || l->getHeader() != &b)
    return;
  SmallVector<BlockEdge *, 4> back_edges;
  double back_weight = 0, entry_weight = 0;
  for (BlockEdge *edge : b.ins)
    if (loops.contains(*l, *edge->source)) {
      back_edges.push_back(edge);
      back_weight += edgeWeight(*edge);
    }
  for (BlockEdge *edge : b.ins)
    if (!loops.contains(*l, *edge->source))
      entry_weight += edgeWeight(*edge);
  if (back_weight <= entry_weight)
    return;
  DenseMap<Operation *, unsigned> positions;
  const AllocState &entry = *entryState(b);
  RegUnits occupied = unallocatable_units;
  for (auto &[v, holder] : entry.current)
    occupied |= units(holder->type.reg);
  for (unsigned i = 0, e = b.operations.size(); i != e; ++i) {
    Operation *op = b.operations[i];
    positions[op] = i;
    occupied |= operationClobbers(*op);
    for (Value *result : op->results)
      if (unsigned reg = result->type.assignedReg())
        occupied |= units(reg);
    for (Operand *o : op->operands)
      if (unsigned reg = o->get()->type.assignedReg())
        occupied |= units(reg);
  }
  auto reads_in = [&](Value *v, SmallVectorImpl<Operand *> &reads) {
    for (Operand &use : v->uses())
      if (use.getOperation() && use.getOperation()->parent == &b)
        reads.push_back(&use);
  };
  SortedValueSet moved_sources;
  for (Value *argument : blockArguments(b)) {
    Constraint &type = argument->type;
    if (type.kind != Constraint::RegClass || !entry.current.contains(argument) || spill_infos.contains(argument) ||
        s.current.contains(argument))
      continue;
    SmallVector<Operand *, 4> reads;
    reads_in(argument, reads);
    if (reads.empty() || reads.size() != argument->getNumUses())
      continue;
    SmallVector<unsigned, 8> classes;
    if (!untiedReadClasses(reads, classes))
      continue;
    Value *source = nullptr;
    bool one_source = !back_edges.empty();
    for (BlockEdge *edge : back_edges) {
      Value *passed = edge->operands[argument->number]->get();
      if (source && source != passed)
        one_source = false;
      source = passed;
    }
    if (!one_source)
      continue;
    Constraint &source_type = source->type;
    Operation *definition = source->getDefiningOperation();
    if (moved_sources.contains(source) || !definition || definition->parent != &b)
      continue;
    unsigned last_read = 0;
    for (Operand *use : reads)
      last_read = std::max(last_read, positions[use->getOperation()]);
    if (positions[definition] <= last_read || source_type.kind != Constraint::RegClass || source_type.tied_to >= 0 ||
        spill_infos.contains(source) || s.current.lookup(source) != source ||
        s.getRegister(source) == entry.getRegister(argument))
      continue;
    SmallVector<Operand *, 4> source_reads;
    reads_in(source, source_reads);
    if (!untiedReadClasses(source_reads, classes))
      continue;
    for (PhysReg reg : getMembers(type.reg_class)) {
      if (!available(occupied, reg) || !contains(source_type.reg_class, reg) ||
          any_of(classes, [&](unsigned reg_class) { return !contains(reg_class, reg); }))
        continue;
      freeRegister(s, source, s.getRegister(source));
      type.reg = reg;
      source_type.reg = reg;
      assignRegister(s, source, reg);
      occupied |= units(reg);
      moved_sources.insert(source);
      break;
    }
  }
}

Allocator::Allocator(MIFunction &f, const CFGInfo &cfg, RegAllocTarget &target)
    : f(f), cfg(cfg), target(target), reverse_post_order(cfg.reverse_post_order), dominators(cfg.dominators),
      loops(cfg.loops), probabilities(cfg.probabilities), frequencies(cfg.frequencies),
      unallocatable_units(target.unallocatable), unallocatable_modeled(target.unallocatable_modeled) {}

void Allocator::run(ArrayRef<PhysReg> callee_saved) {
  assert(f.hasProperty(FunctionProperty::Scheduled));
  live = std::make_unique<Liveness>(f);
  std::optional<RegisterPressure> pressure;
  if (!target.pressure_banks.empty() && loops.getNumLoops() != 1)
    pressure = computeRegisterPressure(f, *live, loops, target.pressure_banks);
  if (pressure && carryLoopInvariants(
                      f, *live, *pressure, loops, frequencies, target,
                      [](const Value &v) { return isRematerializable(&v); }, carried)) {
    live = std::make_unique<Liveness>(f);
    pressure = computeRegisterPressure(f, *live, loops, target.pressure_banks);
  }
  flow = std::make_unique<FlowInfo>(f, *live, cfg, [&](const Value &v) { return target.getCopyClass(v); });
  computeValueOrder();
  spill_leader.reset(f.getNumValueIds());
  origins.reset(f.getNumValueIds());
  boundary_parameters.resize(f.getNumBlockNumbers());
  entry_states.reset(f.getNumBlockNumbers());
  exit_states.reset(f.getNumBlockNumbers());
  prepareLoopCosts(pressure ? &*pressure : nullptr);
  findCalls();
  findUnsaved(callee_saved);
  coalesceSpillSlots();

  Vec<BlockEdge *> edges;
  for (Block *b : reverse_post_order) {
    current_block = b;
    FlowCursor next_uses = cursor(*b);
    const EntryLocations entry = computeEntryState(*b, next_uses);
    // Each edge is recorded once, when both of its ends are allocated.
    for (BlockEdge *edge : b->ins)
      if (exitState(*edge->source))
        edges.push(f.alloc.temp, edge);

    RegAllocState state(*this, *b, unallocatable_units, next_uses);
    seedState(state, entry);
    entry_states.set(*b, snapshot(state));
    allocateBlock(state, *b);
    coalesceHeaderRegisters(state, *b);
    exit_states.set(*b, snapshot(state));
    for (BlockEdge *edge : b->outs)
      if (exitState(*edge->dest))
        edges.push(f.alloc.temp, edge);
  }

  for (BlockEdge *edge : edges)
    reconcileFrom(*edge);

  // Last, so that every eviction point is on record before the stores that
  // have to reach them are placed.
  emitDeferredSpills();
  nameRestoredValues();
  for (Value *argument : demoted_arguments) {
    (void)argument;
    assert(!argument->hasUses() && "argument in memory is still read");
  }
  for (Block *b : f.blocks)
    for (auto &[v, parameter] : boundary_parameters[b->number])
      if (!entryState(*b)->current.contains(v)) {
        assert(!parameter->hasUses());
        removeBlockArgument(*parameter);
      }
  simplifyBoundaryParameters();
  sinkRecreations();
  foldAllocatedReloads();
  // Allocation leaves values nobody reads: a chain of preservation copies
  // that a later spill made unnecessary, a definition every use of which got
  // its own recreation, and block arguments for restored values that the
  // block evicted before reading.
  removeDeadCode(f);
  if (foldAllocatedConstants())
    removeDeadCode(f);
}

void allocateRegisters(MIFunction &f, const CFGInfo &cfg, RegAllocTarget &target, ArrayRef<PhysReg> callee_saved) {
  Allocator(f, cfg, target).run(callee_saved);
  f.alloc.temp.reset();
}
} // namespace lamvil::mir
