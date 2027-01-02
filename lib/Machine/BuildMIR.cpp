//===- BuildMIR.cpp - From selected instructions to MIR -------------------===//
// Physical registers only live within a block, from a copy to the instruction
// that needs one, so what they hold is known: the values take their place.
#include "Machine/BuildMIR.h"

namespace lamvil::mir {
static unsigned subRegOf(lamvil::SubReg sub) {
  static constexpr unsigned subs[] = {sub_none, sub_8bit, sub_16bit, sub_32bit};
  return subs[unsigned(sub)];
}

static unsigned clobbersField(const OperationName &name) {
  unsigned n = 0;
  while (name.fields[n].kind != PropertyKind::Clobbers)
    ++n;
  return n;
}

Value &MIRBuilder::makeArbitrary(RegClass c) {
  const Constraint type = constraintOf(c);
  Operation &op = f.createOperation(GenericOp::arbitrary);
  op.props[0].integer = type.reg_class;
  Value &v = op.addResult(type);
  insertAtEnd(*current, op);
  return v;
}

void MIRBuilder::placeRecords(Operation &op) {
  if (op.name->opcode == MOpcode::NONE || !(op.name->findSpec(OperandSpec::WriteState) ||
                                            op.hasTrait(Trait::Terminator | Trait::Keep | Trait::SideEffects)))
    return;
  last_effect = &op;
  if (pending_records.empty())
    return;
  op.records = f.records.size() + 1;
  pending_records.back().is_last = true;
  f.records.append({pending_records.begin(), pending_records.end()});
  pending_records.clear();
}

Value &MIRBuilder::frameState() {
  if (!frame_state)
    frame_state = &makeFrameState(f);
  return *frame_state;
}

Value &MIRBuilder::arbitraryState() {
  if (!arbitrary_state) {
    Operation &op = f.createOperation(GenericOp::arbitrary_state);
    arbitrary_state = &op.addResult(Constraint::state());
    f.getEntry().operations.insert(f.alloc, 0, &op);
    op.parent = &f.getEntry();
  }
  return *arbitrary_state;
}

Value &MIRBuilder::orderedState() {
  if (loads.size() == 1) {
    effect = loads.front();
  } else if (!loads.empty()) {
    Operation &join = f.createOperation(GenericOp::state_join);
    for (Value *v : loads)
      join.addOperand(Constraint::state(), v);
    effect = &join.addResult(Constraint::state());
    append(join);
  }
  loads.clear();
  return *effect;
}

Value *MIRBuilder::valueOf(const MOperand &x) {
  if (x.index < first_virtual)
    return phys[physReg(x.index)];
  if (x.index == outgoing_base) {
    // The address of the arguments of a call, as a value.
    AddressMode mode;
    mode.has_address = true;
    mode.address = {.symbol_kind = ConstantAddress::Slot, .object = outgoing};
    Operation &lea = buildOperation(f, traits.address, {}, nullptr, &mode);
    lea.addOperand(Constraint::state(), &frameState());
    // Allocas around the call move the arguments.
    if (in.has_dynamic_stack) {
      lea.addOperand(Constraint::state(), &orderedState());
      effect = &lea.addResult(Constraint::state());
    }
    return append(lea).results[0];
  }
  return vregs[x.index - first_virtual];
}

void MIRBuilder::define(const MOperand &x, Value &v) {
  (x.index < first_virtual ? phys[physReg(x.index)] : vregs[x.index - first_virtual]) = &v;
}

AddressMode MIRBuilder::address(const MMem &a, Value *&base, Value *&index, bool &in_frame) {
  AddressMode mode;
  mode.segment = a.segment, mode.is_volatile = a.is_volatile;
  mode.address.offset = a.disp;
  auto reg = [&](MReg r) { return r == no_mreg ? nullptr : valueOf({.kind = MOperand::Use, .index = r}); };
  index = reg(a.index);
  switch (a.base_kind) {
  case MMem::None:
    break;
  case MMem::Reg:
    if (a.base == outgoing_base)
      mode.address.symbol_kind = ConstantAddress::Slot, mode.address.object = outgoing;
    else
      base = reg(a.base);
    break;
  case MMem::Frame:
    mode.address.symbol_kind = ConstantAddress::Slot, mode.address.object = slots[a.base];
    break;
  case MMem::Symbol:
    mode.address.symbol_kind = ConstantAddress::Global, mode.address.symbol = a.base;
    mode.address.relocation = a.reloc == Reloc::None ? Reloc::PC32 : a.reloc;
    // Relative to the thread pointer: the only register is the base.
    if (a.reloc == Reloc::TPOFF32)
      std::swap(base, index);
    break;
  case MMem::Constant:
    mode.address.symbol_kind = ConstantAddress::Constant, mode.address.symbol = a.base;
    mode.address.relocation = Reloc::PC32;
    break;
  case MMem::JumpTable:
    mode.address.symbol_kind = ConstantAddress::JumpTable, mode.address.table_block = current;
    mode.address.relocation = a.reloc == Reloc::None ? Reloc::PC32 : a.reloc;
    break;
  }
  assert((!index || std::has_single_bit(a.scale)) && "an address that no instruction has");
  if (index)
    mode.scale = std::countr_zero(a.scale), mode.extension = a.extension;
  in_frame = mode.address.object;
  mode.has_address = a.disp || mode.address.symbol_kind != ConstantAddress::NoSymbol || (!base && !index);
  return mode;
}

//===----------------------------------------------------------------------===//
// Blocks
//===----------------------------------------------------------------------===//

OwnedVec<uint32_t> MIRBuilder::reversePostOrder() const {
  struct Visit {
    uint32_t block, next;
  };
  Temp &temp = f.alloc.temp;
  OwnedVec<uint32_t> order;
  Vec<bool> seen(temp, in.blocks.size(), false);
  Vec<Visit> stack;
  stack.push(temp, {0, 0});
  seen[0] = true;
  while (!stack.empty()) {
    auto &[b, next] = stack.back();
    std::span<const MSucc> succs = in.succsOf(in.blocks[b]);
    if (next == succs.size()) {
      order.push(b);
      stack.pop();
    } else if (uint32_t to = succs[next++].block; !seen[to]) {
      seen[to] = true;
      stack.push(temp, {to, 0});
    }
  }
  std::reverse(order.begin(), order.end());
  return order;
}

void MIRBuilder::createBlocks() {
  for (const MFrameObject &x : in.frame) {
    StackObject &slot = f.createStackObject(x.size, uint64_t(1) << x.align);
    slot.rank = x.rank;
    slot.has_incoming_offset = x.is_fixed;
    slot.incoming_offset = x.offset + traits.return_address_bytes;
    slots.push(&slot);
  }
  pad_blocks.assign(in.pads.size(), 0);
  for (uint32_t b : in.layout) {
    if (!blocks[b])
      continue;
    number = b;
    blocks[b] = current = &addBlock();
    current->addArgument(Constraint::state());
    if (b && in.has_dynamic_stack)
      stack_arguments[b] = &current->addArgument(Constraint::fixedReg(traits.stack));
    std::span<const uint32_t> insts = in.instsOf(in.blocks[b]);
    for (uint32_t n : insts) {
      const MInst &i = in.insts[n];
      if (i.opc != MOpcode::PHI)
        break;
      const MOperand &def = in.operands[i.first_operand];
      define(def, current->addArgument(constraintOf(in.vregs[def.index - first_virtual])));
    }
    if (uint32_t pad = in.blocks[b].pad; pad != ~0u) {
      pad_blocks[pad] = b;
      current->addArgument(constraintOf(RegClass::GR64));
      current->addArgument(constraintOf(RegClass::GR64));
    }
    if (!insts.empty() && return_regs.empty())
      if (const MInst &last = in.insts[insts.back()]; last.opc == MOpcode::RET)
        for (const MOperand &x : in.operandsOf(last).subspan(1))
          return_regs.push(x);
  }
  Block &entry = f.getEntry();
  for (Reg r : in.live_ins)
    phys[physReg(r)] = &entry.addArgument(Constraint::fixedReg(physReg(r)));
  exit = &f.createBlock();
  source_of.push(~0u);
  exit->addArgument(Constraint::state());
  for (const MOperand &x : return_regs)
    exit->addArgument(Constraint::fixedReg(physReg(x.index)));
  stack_pointer = &entry.addArgument(Constraint::fixedReg(traits.stack));
  exit->addArgument(Constraint::fixedReg(traits.stack));
}

void MIRBuilder::setProbabilities(std::span<const uint32_t> weights) {
  uint64_t sum = 0;
  for (uint32_t w : weights)
    sum += w;
  SmallVector<uint32_t, 8> numerators;
  for (uint32_t w : weights)
    numerators.push_back(sum ? (uint64_t(w) << 31) / sum : (uint64_t(1) << 31) / weights.size());
  current->props.has_probabilities = true;
  current->props.probabilities = f.copyArray(ArrayRef<uint32_t>(numerators));
}

uint32_t MIRBuilder::weightOf(uint32_t to) const {
  for (const MSucc &s : in.succsOf(in.blocks[number]))
    if (s.block == to)
      return s.weight;
  unreachable("jump to a block that is no successor");
}

// The call ends the block. It returns to a new one, and unwinds to one that
// only jumps to the landing pad: that has other values in its registers there.
void MIRBuilder::endWithInvoke(Operation &call) {
  call.name = &getOperation(invokeOf(call.name->opcode));
  uint32_t body = pad_blocks[invoke_pad];
  uint32_t unwinds = weightOf(body), returns = 0;
  for (const MSucc &s : in.succsOf(in.blocks[number]))
    returns += s.block != body ? s.weight : 0;
  setProbabilities(std::array{returns, unwinds});
  Block &invoke = *current, &normal = addBlock(), &pad = addBlock();
  invoke.addSuccessor(normal);
  pad.props.landing_pad = true;
  pad.props.pad_number = invoke_pad;
  BlockEdge &unwind = invoke.addSuccessor(pad);
  pad.addArgument(Constraint::state());
  unwind.addOperand(effect);
  // The unwinder sets these registers.
  for (PhysReg r : {traits.exception, traits.selector}) {
    pad.addArgument(Constraint::fixedReg(r));
    unwind.addOperand(&makeArbitrary(RegClass::GR64));
  }
  current = &pad;
  append(f.createOperation(getOperation(MOpcode::JMP_1)));
  pad.addSuccessor(*blocks[body]);
  current = &normal;
}

// Adds what the edges into block `b` pass to its arguments.
void MIRBuilder::fillEdges(uint32_t b) {
  // By the block that the edge comes from.
  SmallVector<std::pair<uint32_t, BlockEdge *>, 8> incoming;
  for (BlockEdge *edge : blocks[b]->ins) {
    Block &source = *edge->source;
    uint32_t from = source_of[source.number];
    edge->addOperand(source.props.landing_pad ? source.arguments[0] : end_states[from]);
    if (stack_arguments[b])
      edge->addOperand(end_stack_pointers[from]);
    incoming.push_back({from, edge});
  }
  std::sort(incoming.begin(), incoming.end(), [](auto &x, auto &y) { return x.first < y.first; });
  for (uint32_t n : in.instsOf(in.blocks[b])) {
    const MInst &i = in.insts[n];
    if (i.opc != MOpcode::PHI)
      break;
    std::span<const MOperand> operands = in.operandsOf(i);
    for (size_t j = 1; j != operands.size(); j += 2) {
      auto it = std::lower_bound(incoming.begin(), incoming.end(), operands[j + 1].index,
                                 [](auto &x, uint32_t from) { return x.first < from; });
      if (it != incoming.end() && it->first == operands[j + 1].index)
        it->second->addOperand(vregs[operands[j].index - first_virtual]);
    }
  }
  for (BlockEdge *edge : blocks[b]->ins) {
    if (edge->source->props.landing_pad)
      for (unsigned n : {1, 2})
        edge->addOperand(edge->source->arguments[n]);
    assert(edge->operands.size() == blocks[b]->arguments.size() && "phi without a value for an edge");
  }
}

// A block that all edges pass one stack pointer to, or its own, has that one.
void MIRBuilder::removeEqualStackPointers() {
  for (bool changed = true; changed;) {
    changed = false;
    for (Value *&argument : stack_arguments) {
      if (!argument)
        continue;
      Value *passed = nullptr;
      bool is_equal = true;
      for (BlockEdge *edge : cast<Block>(argument->owner)->ins) {
        Value *v = edge->operands[argument->number]->get();
        is_equal &= v == argument || !passed || v == passed;
        if (v != argument)
          passed = v;
      }
      if (!is_equal || !passed)
        continue;
      argument->replaceAllUsesWith(*passed);
      removeBlockArgument(*argument);
      argument = nullptr;
      changed = true;
    }
  }
}

//===----------------------------------------------------------------------===//
// Instructions
//===----------------------------------------------------------------------===//

// Allocas move the stack pointer. Reads and writes of it are effects, so that
// each read comes before the next write, and a write after what may still use
// the memory that it frees.
void MIRBuilder::copyStackPointer(std::span<const MOperand> operands) {
  bool is_write = isStack(operands[0]);
  if (!in.has_dynamic_stack || outgoing)
    return fail("stack pointer");
  Operation &move = buildOperation(f, traits.move, {is_write ? valueOf(operands[1]) : stack_pointer});
  move.addOperand(Constraint::state(), &orderedState());
  effect = &move.addResult(Constraint::state());
  append(move);
  if (is_write) {
    move.results[0]->type = Constraint::fixedReg(traits.stack);
    stack_pointer = move.results[0];
  } else {
    define(operands[0], *move.results[0]);
  }
}

// A copy is no instruction: the result is the value, or a part of it.
void MIRBuilder::buildCopy(std::span<const MOperand> operands) {
  const MOperand &to = operands[0], &from = operands[1];
  if (isStack(from) && outgoing && to.index >= first_virtual) {
    outgoing_base = to.index;
    return;
  }
  if (isStack(to) || isStack(from))
    return copyStackPointer(operands);
  Value *v = valueOf(from);
  assert(v && "copy of a register without a value");
  // The class of the virtual register tells a scalar argument or result from a vector.
  if (from.index < first_virtual && to.index >= first_virtual)
    if (const RegClass c = in.vregs[to.index - first_virtual]; c == RegClass::FR32 || c == RegClass::FR64)
      v->scalar_bits = c == RegClass::FR32 ? 32 : 64;
  define(to, *v);
}

// Whether the result may depend on the rounding mode: an operation with a source and a result in registers, one of them
// for floating-point numbers. Comparisons write flags, and do not round.
bool MIRBuilder::isRounded(const OperationName &name) const {
  const RegUnits float_registers = getClassUnits(classNumber(RegClass::VR128));
  bool reads = false, writes = false, is_float = false;
  for (const OperandSpec &spec : name.specs) {
    if (spec.kind != OperandSpec::ReadRegister && spec.kind != OperandSpec::WriteRegister)
      continue;
    if (spec.is_fixed_reg)
      return false;
    (spec.kind == OperandSpec::ReadRegister ? reads : writes) = true;
    is_float |= getClassUnits(spec.reg_or_class).intersects(float_registers);
  }
  return reads && writes && is_float;
}

Operation &MIRBuilder::buildInstruction(const MInst &i, MOpcode opc) {
  const OperationName &name = getOperation(opc);
  std::span<const MOperand> operands = in.operandsOf(i);
  bool is_call = name.hasTrait(Trait::Call);
  assert(!name.specs.empty() && "opcode without a description");

  SmallVector<Value *, 6> sources;
  AddressMode mode;
  Value *base = nullptr, *index = nullptr, *state = nullptr;
  const MMem *mem = nullptr;
  bool in_frame = false;
  for (const OperandSpec &spec : name.specs) {
    if (spec.kind == OperandSpec::ReadRegister) {
      Value *v = spec.is_fixed_reg ? phys[spec.reg_or_class] : valueOf(operands[spec.mc_operand]);
      assert(v && "read of a register without a value");
      sources.push_back(v);
    } else if (spec.kind == OperandSpec::Address) {
      mem = &in.mems[operands[spec.mc_operand].index];
      mode = address(*mem, base, index, in_frame);
    }
  }
  const bool is_rounded = in.accesses_float_environment && isRounded(name);
  // Volatile and atomic loads are ordered like stores.
  bool is_ordered = false, is_constant = mem && mem->is_invariant && !is_rounded;
  if (name.findSpec(OperandSpec::AntiDependencyState)) {
    is_ordered = !mem || mem->is_volatile;
    state = is_ordered ? &orderedState() : !is_constant ? effect : in_frame ? &frameState() : &arbitraryState();
  } else if (name.findSpec(OperandSpec::ReadState)) {
    state = &orderedState();
  }

  Operation &op = buildOperation(f, opc, ArrayRef<Value *>(sources), state, mem ? &mode : nullptr, base, index);
  for (const OperandSpec &spec : name.specs) {
    if (spec.field < 0 || spec.mc_operand < 0 || spec.kind == OperandSpec::Address)
      continue;
    const MOperand &x = operands[spec.mc_operand];
    Property &p = op.props[spec.field];
    if (spec.kind == OperandSpec::Immediate) {
      if (x.kind == MOperand::Symbol) {
        p.is_address = true;
        p.address.address = {
            .offset = x.imm, .relocation = Reloc::Abs32S, .symbol_kind = ConstantAddress::Global, .symbol = x.index};
      } else {
        p.integer = x.imm;
      }
    } else if (spec.kind == OperandSpec::ConditionCode) {
      p.condition_code = conditionOn(*phys[traits.flags], x.imm);
    } else if (spec.kind == OperandSpec::CallTarget) {
      p.address.has_address = true;
      p.address.address = {
          .relocation = Reloc::PLT32, .symbol_kind = ConstantAddress::Global, .symbol = uint32_t(x.index)};
    }
  }
  for (const MOperand &x : operands)
    if (x.kind == MOperand::ImplicitUse)
      op.addOperand(Constraint::fixedReg(physReg(x.index), subRegOf(x.sub)), phys[physReg(x.index)]);
  if (in_frame || is_call)
    op.addOperand(Constraint::state(), &frameState());
  if (is_rounded && !state) {
    op.addOperand(Constraint::state(), effect);
    loads.push_back(&op.addResult(Constraint::state()));
  }
  append(op);

  if (is_call) {
    RegUnits &clobbers = op.props[clobbersField(name)].units = clobbersOf(i);
    if (std::ranges::binary_search(in.preserve_none_calls, uint32_t(&i - in.insts.begin())))
      clobbers |= traits.callee_saved;
    std::fill(std::begin(phys), std::end(phys), nullptr);
  }
  for (const OperandSpec &spec : name.specs) {
    if (spec.kind == OperandSpec::WriteState) {
      effect = op.results[spec.index];
    } else if (spec.kind == OperandSpec::AntiDependencyState) {
      if (is_ordered)
        effect = op.results[spec.index];
      else if (!is_constant)
        loads.push_back(op.results[spec.index]);
    } else if (spec.kind == OperandSpec::WriteRegister) {
      Value &result = *op.results[spec.index];
      spec.is_fixed_reg ? void(phys[spec.reg_or_class] = &result) : define(operands[spec.mc_operand], result);
    }
  }
  for (const MOperand &x : operands)
    if (x.kind == MOperand::ImplicitDef)
      phys[physReg(x.index)] = &op.addResult(Constraint::fixedReg(physReg(x.index), subRegOf(x.sub)));
  if (is_call && invoke_pad != ~0u)
    endWithInvoke(op);
  return op;
}

void MIRBuilder::build(const MInst &i) {
  std::span<const MOperand> operands = in.operandsOf(i);
  loc = i.loc;
  switch (i.opc) {
  case MOpcode::PHI:
  case MOpcode::LIFETIME_START:
  case MOpcode::LIFETIME_END:
    return;
  case MOpcode::DBG_VALUE: {
    const Value *v = operands[1].index != no_mreg ? vregs[operands[1].index - first_virtual] : nullptr;
    const ArrayRef<Operation *> before = current->operations;
    // Only copies of the arguments of the function can come first.
    const bool is_at_start = operands[2].imm;
    pending_records.push_back({uint32_t(operands[0].imm), v ? v->id : ~0u,
                               is_at_start || before.empty() ? ~0u : before.back()->id,
                               last_effect && last_effect->parent == current ? last_effect->id : ~0u, first_operation,
                               v && v->type.sub_reg != sub_none});
    return;
  }
  case MOpcode::COPY:
    return buildCopy(operands);
  case MOpcode::ANYEXT:
    return define(operands[0], *valueOf(operands[1]));
  case MOpcode::SUBREG_TO_REG: {
    Value *v = valueOf(operands[1]);
    if (!clearsUpperHalf(*v))
      v = append(buildOperation(f, traits.move32, {v})).results[0];
    return define(operands[0], *v);
  }
  case MOpcode::IMPLICIT_DEF:
    return define(operands[0], makeArbitrary(in.vregs[operands[0].index - first_virtual]));
  case MOpcode::INVOKE_BEGIN:
    invoke_pad = operands[0].imm;
    return;
  case MOpcode::INVOKE_END:
    invoke_pad = ~0u;
    return;
  case MOpcode::ADJCALLSTACKDOWN64:
    if (operands[0].imm) {
      outgoing = &f.createStackObject(operands[0].imm, 16);
      outgoing->has_outgoing_offset = true;
    }
    return;
  case MOpcode::ADJCALLSTACKUP64:
    outgoing = nullptr, outgoing_base = no_mreg;
    return;
  default:
    if (!buildSpecial(i))
      buildInstruction(i);
  }
}

//===----------------------------------------------------------------------===//
// Terminators
//===----------------------------------------------------------------------===//

void MIRBuilder::jump(uint32_t to) {
  append(f.createOperation(getOperation(MOpcode::JMP_1)));
  current->addSuccessor(*blocks[to]);
}

void MIRBuilder::branch(unsigned condition, uint32_t taken, uint32_t other) {
  if (taken == other)
    return jump(taken);
  Value *flags = phys[traits.flags];
  Operation &jcc = append(buildOperation(f, traits.branch, {flags}));
  *getTestedCondition(jcc) = conditionOn(*flags, condition);
  current->addSuccessor(*blocks[taken]);
  current->addSuccessor(*blocks[other]);
  setProbabilities(std::array{weightOf(taken), weightOf(other)});
}

// An edge for each successor, and for each entry of the table the edge it takes.
void MIRBuilder::tableJump(const MInst &i) {
  append(buildOperation(f, i.opc, {valueOf(in.operands[i.first_operand])}));
  SmallVector<uint32_t, 8> weights;
  std::span<const MSucc> succs = in.succsOf(in.blocks[number]);
  for (const MSucc &s : succs) {
    current->addSuccessor(*blocks[s.block]);
    weights.push_back(s.weight);
  }
  setProbabilities(weights);
  // The block refers to exactly one jump table, by an address or a load.
  uint32_t table = ~0u;
  for (uint32_t n : in.instsOf(in.blocks[number]))
    for (const MOperand &x : in.operandsOf(in.insts[n]))
      if (x.kind == MOperand::Mem && in.mems[x.index].base_kind == MMem::JumpTable)
        table = in.mems[x.index].base;
  SmallVector<unsigned, 32> entries;
  const MJumpTable &t = in.jump_tables[table];
  Vec<unsigned> edge_of(f.alloc.temp, blocks.size(), 0);
  for (unsigned j = 0; j != succs.size(); ++j)
    edge_of[succs[j].block] = j;
  for (uint32_t to : in.table_blocks.slice(t.first, t.num_blocks))
    entries.push_back(edge_of[to]);
  current->props.has_jump_table = true;
  current->props.jump_table = f.copyArray(ArrayRef<unsigned>(entries));
}

void MIRBuilder::returnFrom(const MInst &i) {
  Operation &ret = append(f.createOperation(getOperation(MOpcode::RET)));
  ret.props[0].integer = 0;
  BlockEdge &edge = current->addSuccessor(*exit);
  edge.addOperand(end_states[number]);
  for (const MOperand &x : in.operandsOf(i).subspan(1))
    edge.addOperand(valueOf(x));
  edge.addOperand(stack_pointer);
}

// A jump to a function that returns for this one: its results are ours.
void MIRBuilder::tailCall(const MInst &i) {
  buildInstruction(i);
  if (current->operations.empty())
    return;
  Operation &op = *current->operations.back();
  BlockEdge &edge = current->addSuccessor(*exit);
  edge.addOperand(effect);
  for (const MOperand &x : return_regs)
    edge.addOperand(&op.addResult(Constraint::fixedReg(physReg(x.index))));
  edge.addOperand(stack_pointer);
}

void MIRBuilder::buildTerminators(std::span<const uint32_t> insts) {
  end_states[number] = &orderedState();
  end_stack_pointers[number] = stack_pointer;
  if (insts.empty()) {
    Operation &op = f.createOperation(getOperation(MOpcode::UNREACHABLE));
    op.addOperand(Constraint::state(), effect);
    op.addResult(Constraint::state());
    append(op);
    return;
  }
  const MInst &first = in.insts[insts.front()];
  std::span<const MOperand> operands = in.operandsOf(first);
  loc = first.loc;
  switch (getOperation(first.opc).shape) {
  case ControlFlow::Jump:
    return jump(operands[0].index);
  case ControlFlow::Indirect:
    return tableJump(first);
  case ControlFlow::Exit:
    return first.opc == MOpcode::RET ? returnFrom(first) : tailCall(first);
  default:
    break;
  }
  // One or two conditional jumps to one block, and one to another.
  uint32_t other = in.operands[in.insts[insts.back()].first_operand].index;
  if (insts.size() == 2)
    return branch(operands[1].imm, operands[0].index, other);
  const MOperand &second = in.operands[in.insts[insts[1]].first_operand + 1];
  std::optional<unsigned> either = eitherOf(operands[1].imm, second.imm);
  if (!either)
    return fail("two conditions");
  branch(*either, operands[0].index, other);
}

void MIRBuilder::buildBlock(uint32_t b) {
  number = b;
  current = blocks[b];
  effect = current->arguments[0];
  loads.clear();
  pending_records.clear();
  first_operation = f.getNumOperationIds();
  // The entry has the arguments of the function.
  if (b)
    std::fill(std::begin(phys), std::end(phys), nullptr);
  if (stack_arguments[b])
    stack_pointer = stack_arguments[b];
  else if (b)
    stack_pointer = f.getEntry().arguments.back();
  if (in.blocks[b].pad != ~0u) {
    unsigned n = current->arguments.size();
    phys[traits.exception] = current->arguments[n - 2];
    phys[traits.selector] = current->arguments[n - 1];
  }
  std::span<const uint32_t> insts = in.instsOf(in.blocks[b]);
  size_t end = insts.size();
  // A trap has no successor and is none of these.
  auto is_terminator = [](MOpcode opc) {
    const OperationName &name = getOperation(opc);
    return name.hasTrait(Trait::Terminator) && name.shape != ControlFlow::NoReturn;
  };
  while (end && is_terminator(in.insts[insts[end - 1]].opc))
    --end;
  for (uint32_t n : insts.first(end)) {
    if (!failure.empty())
      return;
    build(in.insts[n]);
    // What is behind a trap is not reached.
    if (getOperation(in.insts[n].opc).shape == ControlFlow::NoReturn) {
      if (!in.succsOf(in.blocks[b]).empty() || end != insts.size())
        fail("instruction behind a trap");
      return;
    }
  }
  buildTerminators(insts.subspan(end));
}

std::string MIRBuilder::run() {
  uint32_t num_blocks = in.blocks.size();
  f.tracks_values = in.has_value_records || (in.describes_calls && (in.has_calls || in.has_tail_calls));
  vregs.assign(in.vregs.size(), nullptr);
  blocks.assign(num_blocks, nullptr);
  end_states.assign(num_blocks, nullptr), end_stack_pointers.assign(num_blocks, nullptr);
  stack_arguments.assign(num_blocks, nullptr);
  // The definitions of a register come before its uses, but for those of a phi.
  OwnedVec<uint32_t> order = reversePostOrder();
  Block placeholder(f, 0);
  for (uint32_t b : order)
    blocks[b] = &placeholder;
  createBlocks();
  for (uint32_t b : order) {
    buildBlock(b);
    if (!failure.empty())
      return failure;
  }
  for (uint32_t b : order)
    fillEdges(b);
  if (in.has_dynamic_stack)
    removeEqualStackPointers();
  f.blocks.push(exit);
  sortIntoDefinitionOrder(f);
  return failure;
}
} // namespace lamvil::mir
