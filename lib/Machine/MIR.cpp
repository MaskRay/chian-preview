//===- MIR.cpp - Machine instructions as a graph --------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
#include "Machine/MIR.h"
#include "Target/AArch64/AArch64Operations.h"
#include "Target/X86/Registers.h"

namespace lamvil::mir {
#include "Target/X86/X86Instructions.inc"
// The operands are those of a64_forms.
#define A64OP(Name, Form, Word, Fields)                                                                                \
  {#Name,                                                                                                              \
   MOpcode::Name,                                                                                                      \
   a64_forms::form_##Name.traits,                                                                                      \
   a64_forms::form_##Name.shape,                                                                                       \
   {a64_forms::form_##Name.specs, a64_forms::form_##Name.num_specs},                                                   \
   {a64_forms::form_##Name.fields, a64_forms::form_##Name.num_fields}},
#include "Target/AArch64/AArch64Operations.def"
};
static_assert(
    [] {
      for (uint32_t i = 0; i != std::size(operations); ++i)
        if (operations[i].opcode != MOpcode(i))
          return false;
      return true;
    }(),
    "run tools/x86-instructions.py");

void Operand::set(Value *fresh) {
  if (v) {
    (prev_use ? prev_use->next_use : v->use_head) = next_use;
    (next_use ? next_use->prev_use : v->use_tail) = prev_use;
    --v->num_uses;
  }
  v = fresh;
  prev_use = next_use = nullptr;
  if (!fresh)
    return;
  prev_use = fresh->use_tail;
  (prev_use ? prev_use->next_use : fresh->use_head) = this;
  fresh->use_tail = this;
  ++fresh->num_uses;
}

void Value::replaceAllUsesWith(Value &fresh) {
  if (&fresh == this || !use_head)
    return;
  for (Operand *o = use_head; o; o = o->next_use)
    o->v = &fresh;
  use_head->prev_use = fresh.use_tail;
  (fresh.use_tail ? fresh.use_tail->next_use : fresh.use_head) = use_head;
  fresh.use_tail = use_tail;
  fresh.num_uses += num_uses;
  use_head = use_tail = nullptr;
  num_uses = 0;
}

Operand &BlockEdge::addOperand(Value *v) {
  Arena &a = source->getFunction().alloc;
  auto *o = a.create<Operand>(this, operands.size());
  operands.push_back(a, o);
  o->set(v);
  return *o;
}

Value &Block::addArgument(Constraint type) {
  auto *v = fn.alloc.create<Value>(fn.takeValueId(), this, arguments.size(), type);
  arguments.push_back(fn.alloc, v);
  return *v;
}

BlockEdge &Block::addSuccessor(Block &dest) {
  auto *edge = fn.alloc.create<BlockEdge>(this, &dest);
  outs.push_back(fn.alloc, edge);
  dest.ins.push_back(fn.alloc, edge);
  return *edge;
}

Operand &Operation::addOperand(Constraint c, Value *v) {
  auto *o = fn.alloc.create<Operand>(this, operands.size(), c);
  operands.push_back(fn.alloc, o);
  o->set(v);
  return *o;
}

Value &Operation::addResult(Constraint type) {
  auto *v = fn.alloc.create<Value>(fn.takeValueId(), this, results.size(), type);
  results.push_back(fn.alloc, v);
  return *v;
}

void insertBefore(Operation &before, Operation &fresh) {
  assert(!fresh.parent && "operation is in a block already");
  Block &b = *before.parent;
  unsigned index = find(b.operations, &before) - b.operations.begin();
  b.operations.insert(b.getFunction().alloc, index, &fresh);
  fresh.parent = &b;
}

static void unlink(Operation &op) {
  ArenaVector<Operation *> &ops = op.parent->operations;
  // From the end, as what is behind it has to move anyway.
  unsigned index = ops.size() - 1;
  while (ops[index] != &op)
    --index;
  ops.erase(index);
  op.parent = nullptr;
}

void insertAtEnd(Block &b, Operation &fresh) {
  assert(!fresh.parent && "operation is in a block already");
  unsigned index = b.operations.size();
  while (index && b.operations[index - 1]->hasTrait(Trait::Terminator))
    --index;
  b.operations.insert(b.getFunction().alloc, index, &fresh);
  fresh.parent = &b;
}

void moveToEnd(Operation &op, Block &b) {
  unlink(op);
  insertAtEnd(b, op);
}

void takePlace(Operation &fresh, Operation &op) {
  fresh.loc = op.loc;
  fresh.records = std::exchange(op.records, 0);
}

void removeOperation(Operation &op) {
  assert(!op.records && "debug records are lost");
  unlink(op);
  for (Operand *o : op.operands)
    o->set(nullptr);
  op.operands.clear();
#ifndef NDEBUG
  for (Value *r : op.results)
    assert(!r->hasUses() && "removing an operation whose result is read");
#endif
  op.results.clear();
}

void removeBlockArguments(Block &b, function_ref<bool(const Value &)> remove) {
  SmallVector<unsigned, 16> kept;
  for (Value *argument : b.arguments)
    if (!remove(*argument))
      kept.push_back(argument->number);
  if (kept.size() == b.arguments.size())
    return;
  for (BlockEdge *edge : b.ins) {
    unsigned next = 0;
    for (unsigned i = 0, e = edge->operands.size(); i != e; ++i) {
      if (next == kept.size() || kept[next] != i) {
        edge->operands[i]->set(nullptr);
        continue;
      }
      edge->operands[next] = edge->operands[i];
      edge->operands[next]->number = next;
      ++next;
    }
    edge->operands.truncate(next);
  }
  for (unsigned i = 0, e = kept.size(); i != e; ++i) {
    b.arguments[i] = b.arguments[kept[i]];
    b.arguments[i]->number = i;
  }
  b.arguments.truncate(kept.size());
}

void removeBlockArgument(Value &arg) {
  Block &b = *cast<Block>(arg.owner);
  unsigned index = arg.number;
  assert(b.arguments[index] == &arg);
  for (BlockEdge *edge : b.ins) {
    edge->operands[index]->set(nullptr);
    edge->operands.erase(index);
    for (unsigned i = index, e = edge->operands.size(); i != e; ++i)
      edge->operands[i]->number = i;
  }
  b.arguments.erase(index);
  for (unsigned i = index, e = b.arguments.size(); i != e; ++i)
    b.arguments[i]->number = i;
}

static constexpr OperandSpec stateSpec(OperandSpec::KindTy kind) {
  OperandSpec spec;
  spec.kind = kind;
  spec.index = 0;
  return spec;
}

constexpr OperandSpec frame_setup_specs[] = {stateSpec(OperandSpec::ReadState), stateSpec(OperandSpec::WriteState)};
constexpr OperandSpec state_join_specs[] = {stateSpec(OperandSpec::WriteState)};
constexpr PropertyField arbitrary_fields[] = {{PropertyKind::RegClass}};

const OperationName GenericOp::arbitrary_state = {.name = "arbitrary_state",
                                                  .traits = Trait::Keep | Trait::Unscheduled};
const OperationName GenericOp::arbitrary = {
    .name = "arbitrary", .traits = Trait::NoCode | Trait::Distinct, .fields = arbitrary_fields};
const OperationName GenericOp::state_join = {.name = "state_join", .traits = Trait::NoCode, .specs = state_join_specs};
const OperationName GenericOp::frame_setup = {
    .name = "frame_setup", .traits = Trait::Unscheduled | Trait::Keep, .specs = frame_setup_specs};

Block &MIFunction::createBlock() { return *alloc.create<Block>(*this, num_block_numbers++); }

Operation &MIFunction::createOperation(const OperationName &name) {
  auto *op = alloc.create<Operation>(*this, num_operation_ids++, &name);
  if (size_t n = name.fields.size()) {
    op->props = static_cast<Property *>(alloc.allocate(n * sizeof(Property), alignof(Property)));
    std::uninitialized_default_construct_n(op->props, n);
  }
  return *op;
}

Operation &MIFunction::cloneOperation(const Operation &op) {
  Operation &clone = createOperation(*op.name);
  std::copy_n(op.props, op.name->fields.size(), clone.props);
  for (Operand *o : op.operands)
    clone.addOperand(o->c, o->get());
  for (Value *r : op.results)
    clone.addResult(r->type);
  return clone;
}

void MIFunction::addTwin(const Value &v, const Value &other) {
  if (!tracks_values)
    return;
  while (twins.size() <= v.id)
    twins.push(~0u);
  if (twins[v.id] == ~0u && leaderOf(other.id) != v.id)
    twins[v.id] = leaderOf(other.id);
}

StackObject &MIFunction::createStackObject(uint64_t size, uint64_t alignment) {
  auto *slot = alloc.create<StackObject>();
  slot->size = size;
  slot->alignment = alignment;
  slot->id = num_stack_objects++;
  return *slot;
}

bool isUncommitted(const Value &v) {
  if (v.type.kind == Constraint::RegClass && v.type.reg)
    return false;
  if (!v.hasUses())
    return true;
  Operand *use = v.getSingleUse();
  return use && use->getReaderBlock() == v.getBlock();
}

bool isFrameReady(const Value *v) {
  const Operation *def = v ? v->getDefiningOperation() : nullptr;
  return def && def->name == &GenericOp::frame_setup;
}

Value &makeFrameState(MIFunction &f) {
  for (Block *b : f.blocks)
    for (Operation *op : b->operations)
      if (op->name == &GenericOp::frame_setup)
        return *op->results[0];
  Block &entry = f.getEntry();
  Value *state = nullptr;
  for (Value *argument : entry.arguments)
    if (argument->type.isState()) {
      state = argument;
      break;
    }
  if (!state) {
    for (Operation *op : entry.operations)
      if (op->name == &GenericOp::arbitrary_state)
        state = op->results[0];
    if (!state) {
      Operation &arbitrary = f.createOperation(GenericOp::arbitrary_state);
      state = &arbitrary.addResult(Constraint::state());
      entry.operations.insert(f.alloc, 0, &arbitrary);
      arbitrary.parent = &entry;
    }
  }
  Operation &setup = f.createOperation(GenericOp::frame_setup);
  setup.addOperand(Constraint::state(), state);
  Value &frame_state = setup.addResult(Constraint::state());
  unsigned position = 0;
  while (position != entry.operations.size() && entry.operations[position]->hasTrait(Trait::Unscheduled))
    ++position;
  entry.operations.insert(f.alloc, position, &setup);
  setup.parent = &entry;
  return frame_state;
}

RegUnits getClobberedUnits(const Operation &op) {
  RegUnits units;
  for (const Value *r : op.results)
    if (r->type.kind == Constraint::FixedReg)
      units |= getUnits(r->type.reg);
  return units |= getClobberMask(op);
}

RegUnits getClobberMask(const Operation &op) {
  RegUnits units;
  ArrayRef<PropertyField> fields = op.name->fields;
  for (unsigned i = 0, e = fields.size(); i != e; ++i)
    if (fields[i].kind == PropertyKind::Clobbers)
      units |= op.props[i].units;
  return units;
}

namespace {
// Walks what an operation reads, states first; a terminator also reads what
// its block hands to the edges.
class ReadCursor {
  bool in_states = true;
  // The edge whose operands are being read, behind those of the operation.
  unsigned edge = 0;
  unsigned index = 0;

  ArrayRef<Operand *> operands() const {
    return edge == 0 ? ArrayRef<Operand *>(op->operands) : ArrayRef<Operand *>(op->parent->outs[edge - 1]->operands);
  }

public:
  Operation *op;

  explicit ReadCursor(Operation *op) : op(op) {}
  // Null at the end.
  Value *next() {
    unsigned num_edges = op->hasTrait(Trait::Terminator) ? op->parent->outs.size() : 0;
    while (true) {
      while (index != operands().size()) {
        Value *v = operands()[index++]->get();
        if (v && v->type.isState() == in_states)
          return v;
      }
      index = 0;
      if (edge != num_edges) {
        ++edge;
        continue;
      }
      if (!in_states)
        return nullptr;
      in_states = false;
      edge = 0;
    }
  }
};
} // namespace

void sortIntoDefinitionOrder(MIFunction &f) {
  Temp &temp = f.alloc.temp;
  Vec<Operation *> order;
  order.reserve(temp, f.getNumOperationIds());
  BitVector seen(f.getNumOperationIds());
  auto is_new = [&](const Operation &op) {
    if (seen.test(op.id))
      return false;
    seen.set(op.id);
    return true;
  };
  auto is_last = [](const Operation &op) {
    return op.hasTrait(Trait::Terminator) && op.parent->getTerminator() == &op;
  };

  // Add root and what it reads, each behind everything it reads. Terminators
  // stay at the ends of their blocks.
  SmallVector<ReadCursor, 16> stack;
  auto walk = [&](Operation *root) {
    if (!is_new(*root))
      return;
    stack.emplace_back(root);
    while (!stack.empty()) {
      Value *v = stack.back().next();
      if (!v) {
        Operation *op = stack.pop_back_val().op;
        if (!is_last(*op))
          order.push(temp, op);
        continue;
      }
      Operation *def = v->getDefiningOperation();
      if (def && def->parent && is_new(*def))
        stack.emplace_back(def);
    }
  };
  for (Block *b : f.blocks)
    if (!b->operations.empty() && is_last(*b->operations.back()))
      walk(b->operations.back());
  for (Block *b : f.blocks)
    for (Operation *op : b->operations)
      walk(op);

  // By block number, how many operations are in place.
  Vec<unsigned> placed;
  placed.assign(temp, f.getNumBlockNumbers(), 0);
  for (Operation *op : order)
    op->parent->operations[placed[op->parent->number]++] = op;
  temp.reset();
}

void sortIncomingEdges(MIFunction &f) {
  for (Block *b : f.blocks)
    b->ins.clear();
  for (Block *b : f.blocks)
    for (BlockEdge *edge : b->outs)
      edge->dest->ins.push_back(f.alloc, edge);
}

Block &splitEdge(MIFunction &f, BlockEdge &edge) {
  Block &source = *edge.source;
  Block &fresh = f.createBlock();
  auto *replacement = f.alloc.create<BlockEdge>(&source, &fresh);
  *find(source.outs, &edge) = replacement;
  fresh.ins.push_back(f.alloc, replacement);
  edge.source = &fresh;
  fresh.outs.push_back(f.alloc, &edge);
  f.blocks.push(&fresh);
  std::rotate(find(reverse(f.blocks), &source).base(), f.blocks.end() - 1, f.blocks.end());

  // It is read on the edge alone and stays uncommitted in the block of its
  // reader.
  for (Operand *o : edge.operands) {
    Value *v = o->get();
    Operation *def = v ? v->getDefiningOperation() : nullptr;
    if (!def || def->name != &GenericOp::arbitrary || def->parent != &source || v->getNumUses() != 1)
      continue;
    source.operations.erase(find(source.operations, def) - source.operations.begin());
    fresh.operations.insert(f.alloc, 0, def);
    def->parent = &fresh;
  }
  return fresh;
}

void splitCriticalEdges(MIFunction &f, const OperationName &jump) {
  // Refilled block by block, so that the blocks of a source's edges go in at
  // the end of the list.
  OwnedVec<Block *> blocks;
  blocks.swap(f.blocks);
  for (Block *b : blocks) {
    f.blocks.push(b);
    if (b->outs.size() <= 1)
      continue;
    SmallVector<BlockEdge *, 8> critical;
    for (BlockEdge *edge : b->outs)
      if (edge->dest->ins.size() > 1 || any_of(edge->dest->arguments, [](const Value *argument) {
            return argument->type.kind == Constraint::RegClass;
          }))
        critical.push_back(edge);
    for (BlockEdge *edge : critical) {
      Block &fresh = splitEdge(f, *edge);
      Operation &op = f.createOperation(jump);
      op.loc = b->getTerminator()->loc;
      insertAtEnd(fresh, op);
    }
  }
  sortIncomingEdges(f);
}
Constraint makeConstraint(const OperandSpec &spec) {
  if (spec.is_fixed_reg)
    return Constraint::fixedReg(spec.reg_or_class, spec.sub_reg);
  const RegisterClass &c = register_classes[spec.reg_or_class];
  return Constraint::regClass(c.whole, c.part);
}

unsigned *getTestedCondition(Operation &op) {
  const OperandSpec *spec = op.name->findSpec(OperandSpec::ConditionCode);
  return spec ? &op.props[spec->field].condition_code : nullptr;
}

Operation &buildOperation(MIFunction &f, MOpcode opcode, ArrayRef<Value *> sources, Value *state,
                          const AddressMode *mode, Value *base, Value *index) {
  const OperationName &name = getOperation(opcode);
  Operation &op = f.createOperation(name);
  // The reads and the writes are each in the order of their index.
  for (const OperandSpec &spec : name.specs) {
    if (spec.kind == OperandSpec::ReadState) {
      op.addOperand(Constraint::state(), state);
    } else if (spec.kind == OperandSpec::ReadRegister) {
      op.addOperand(makeConstraint(spec), sources.front());
      sources = sources.drop_front();
    }
  }
  assert(sources.empty() && "more sources than the opcode reads");
  if (mode) {
    const OperandSpec *spec = name.findSpec(OperandSpec::Address);
    const PropertyField &field = name.fields[spec->field];
    AddressMode &fresh = op.props[spec->field].address;
    fresh = *mode;
    fresh.base = fresh.index = -1;
    if (base) {
      fresh.base = op.operands.size();
      op.addOperand(Constraint::regClass(field.reg_class), base);
    }
    if (index) {
      fresh.index = op.operands.size();
      op.addOperand(Constraint::regClass(field.reg_class, mode->extension ? sub_32bit : 0), index);
    }
  }
  for (const OperandSpec &spec : name.specs) {
    if (spec.kind == OperandSpec::WriteState || spec.kind == OperandSpec::AntiDependencyState)
      op.addResult(Constraint::state());
    if (spec.kind != OperandSpec::WriteRegister)
      continue;
    Value &result = op.addResult(makeConstraint(spec));
    if (spec.tied_to >= 0) {
      result.type.tied_to = spec.tied_to;
      op.operands[spec.tied_to]->c.tied_to = result.number;
    }
  }
  return op;
}

bool clearsUpperHalf(const Value &v) {
  const Operation *def = v.getDefiningOperation();
  return def && def->name != &GenericOp::arbitrary && !def->hasTrait(Trait::Call) && v.type.sub_reg == sub_32bit;
}
} // namespace lamvil::mir
