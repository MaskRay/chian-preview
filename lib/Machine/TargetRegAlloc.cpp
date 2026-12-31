//===- TargetRegAlloc.cpp - Copies, spills and reloads of a target --------===//
#include "Machine/TargetRegAlloc.h"

namespace lamvil::mir {
static bool isVector(const RegisterMoves &moves, const Value &v) {
  return v.type.kind == Constraint::FixedReg
             ? contains(moves.vector_class, v.type.reg)
             : v.type.kind == Constraint::RegClass && isSubClass(v.type.reg_class, moves.vector_class);
}

// The registers a copy of v may be in: those of its class, and for one in a
// fixed register the whole class of that kind. Flags have none.
static unsigned getCopyClass(const RegisterMoves &moves, const Value &v) {
  if (v.type.kind == Constraint::RegClass)
    return v.type.reg_class;
  if (v.type.kind == Constraint::FixedReg)
    for (unsigned reg_class : {moves.general_class, moves.vector_class})
      if (contains(reg_class, v.type.reg))
        return reg_class;
  return no_class;
}

// Whether v is a general purpose value of at most 32 bits by its own type:
// a 32-bit move then moves all of it.
static bool isNarrow(const Value &v) { return v.type.isRegister() && v.type.sub_reg; }

// The bits of a general purpose register that a subregister reaches up to; 0
// for any other.
static unsigned getSubRegBits(unsigned sub_reg) {
  switch (sub_reg) {
  case sub_8bit:
    return 8;
  case sub_16bit:
    return 16;
  case sub_32bit:
    return 32;
  default:
    return 0;
  }
}

// How many low bits of its register an operand reads; 0 for all of them.
static unsigned getOperandBits(const RegisterMoves &moves, const Operand &o) {
  // The low 32 bits of the sum depend on those of each register alone.
  if (o.getOperation()->name->opcode == moves.address32)
    return 32;
  return o.c.isRegister() ? getSubRegBits(o.c.sub_reg) : 0;
}

// Whether a reader of v, 32 bits, may depend on the rest of its register.
static bool isReadWhole(const RegisterMoves &moves, const Value &v) {
  return any_of(v.uses(), [&](const Operand &o) {
    if (const BlockEdge *edge = o.getEdge())
      return !isNarrow(*edge->dest->arguments[o.number]);
    return !getOperandBits(moves, o);
  });
}

Value &copyInto(MIFunction &f, const RegisterMoves &moves, Operation &before, Value &v, unsigned reg) {
  Operation &op = buildOperation(f,
                                 isVector(moves, v) ? moves.move_vector
                                 : isNarrow(v)      ? moves.move32
                                                    : moves.move64,
                                 {&v});
  insertBefore(before, op);
  f.addTwin(*op.results[0], v);
  op.results[0]->type.reg = reg;
  return *op.results[0];
}

bool isRegisterCopy(const RegisterMoves &moves, const Operation &op) {
  const MOpcode opcode = op.name->opcode;
  if (opcode == moves.move32 && !clearsUpperHalf(*op.operands[0]->get()) && isReadWhole(moves, *op.results[0]))
    return false;
  return (opcode == moves.move32 || opcode == moves.move64 || opcode == moves.move_vector) && op.operands.size() == 1 &&
         op.results.size() == 1 && op.operands[0]->c.sub_reg == op.results[0]->type.sub_reg;
}

StackObject *getSpillSlot(const Operation &op) {
  const AddressMode &mode = op.props[op.name->findSpec(OperandSpec::Address)->field].address;
  if (!mode.has_address || mode.address.offset != 0 || mode.base != -1 || mode.index != -1)
    return nullptr;
  StackObject *slot = mode.address.object;
  return slot && !slot->has_incoming_offset ? slot : nullptr;
}

// The vector values of which only the low 32 or 64 bits mean anything, with that
// number: what an instruction writes as a scalar has unspecified bits above,
// and what all readers read as a scalar needs none.
static DenseMap<const Value *, unsigned> findScalars(const RegisterMoves &moves, MIFunction &f) {
  constexpr unsigned all = 128;
  // The low bits of a vector register that the class of an operand stands for.
  auto scalar_bits = [&](const OperandSpec &spec) {
    return spec.is_fixed_reg                              ? 0
           : spec.reg_or_class == moves.scalar_classes[0] ? 32
           : spec.reg_or_class == moves.scalar_classes[1] ? 64
                                                          : 0;
  };
  // The bits written and those read, both grown from none.
  DenseMap<const Value *, unsigned> written, read;
  auto is_vector = [&](const Value &v) { return v.type.isRegister() && isVector(moves, v); };
  SmallVector<const Value *, 32> pending;
  auto grow = [&](DenseMap<const Value *, unsigned> &bits, const Value &v, unsigned fresh) {
    unsigned &old = bits[&v];
    if (fresh <= old)
      return;
    old = fresh;
    pending.push_back(&v);
  };
  for (Block *b : f.blocks) {
    if (b == &f.getEntry() || b->ins.empty())
      for (const Value *arg : b->arguments)
        if (is_vector(*arg))
          grow(written, *arg, arg->scalar_bits ? arg->scalar_bits : all);
    for (const Operation *op : b->operations) {
      SmallVector<unsigned, 4> results(op->results.size(), all);
      for (const OperandSpec &spec : op->name->specs)
        if (spec.kind == OperandSpec::WriteRegister && spec.index >= 0 && unsigned(spec.index) < results.size())
          if (unsigned bits = scalar_bits(spec))
            results[spec.index] = bits;
      for (const Value *r : op->results)
        if (is_vector(*r) && !isArbitrary(r))
          grow(written, *r, r->scalar_bits ? r->scalar_bits : results[r->number]);
    }
  }
  if (pending.empty())
    return {};
  while (!pending.empty()) {
    const Value *v = pending.pop_back_val();
    for (const Operand &use : v->uses())
      if (const BlockEdge *edge = use.getEdge())
        if (const Value *arg = edge->dest->arguments[use.number]; is_vector(*arg))
          grow(written, *arg, written.lookup(v));
  }

  for (Block *b : f.blocks) {
    if (b == f.blocks.back())
      for (const Value *arg : b->arguments)
        if (is_vector(*arg))
          grow(read, *arg, all);
    for (const Operation *op : b->operations) {
      SmallVector<unsigned, 8> operands(op->operands.size(), all);
      for (const OperandSpec &spec : op->name->specs)
        if (spec.kind == OperandSpec::ReadRegister && spec.index >= 0 && unsigned(spec.index) < operands.size())
          if (unsigned bits = scalar_bits(spec))
            operands[spec.index] = bits;
      for (const Operand *o : op->operands)
        if (is_vector(*o->get()))
          grow(read, *o->get(), operands[o->number]);
    }
  }
  while (!pending.empty()) {
    const Value *arg = pending.pop_back_val();
    if (auto *b = dyn_cast<Block>(arg->owner))
      for (const BlockEdge *edge : b->ins)
        if (const Value *v = edge->operands[arg->number]->get(); is_vector(*v))
          grow(read, *v, read.lookup(arg));
  }

  DenseMap<const Value *, unsigned> scalars;
  for (auto [v, bits] : written)
    if (unsigned needed = std::min(bits, read.lookup(v)); needed && needed < all)
      scalars[v] = needed;
  return scalars;
}

// The values that are whole general purpose registers by their type and
// whose readers all read 32 bits or fewer: operands of a subregister, and
// edges into arguments that are narrow or such values themselves. What the
// function returns is read whole. A 32-bit move then moves all that is read.
static DenseSet<const Value *> findNarrowReads(const RegisterMoves &moves, MIFunction &f) {
  DenseSet<const Value *> candidates;
  auto is_whole_register = [&](const Value &v) {
    return v.type.isRegister() && !v.type.sub_reg && !isArbitrary(&v) && getCopyClass(moves, v) == moves.general_class;
  };
  std::vector<const Value *> order;
  for (Block *b : f.blocks) {
    if (b != f.blocks.back())
      for (Value *argument : b->arguments)
        // Parameters without a reader are only there for debuggers.
        if (is_whole_register(*argument) && argument->hasUses())
          order.push_back(argument);
    for (Operation *op : b->operations)
      for (Value *r : op->results)
        if (is_whole_register(*r))
          order.push_back(r);
  }
  insert_range(candidates, order);
  auto is_read_narrow = [&](const Value &v) {
    for (Operand &use : v.uses()) {
      if (use.getOperation()) {
        if (!getOperandBits(moves, use))
          return false;
        continue;
      }
      const Value *argument = use.getEdge()->dest->arguments[use.number];
      if (!isNarrow(*argument) && !candidates.count(argument))
        return false;
    }
    return true;
  };
  // Take out what is read whole, then what reaches an argument taken out.
  std::vector<const Value *> wide;
  for (const Value *v : order)
    if (!is_read_narrow(*v))
      wide.push_back(v);
  while (!wide.empty()) {
    const Value *v = wide.back();
    wide.pop_back();
    if (!candidates.erase(v))
      continue;
    if (auto *b = dyn_cast<Block>(v->owner))
      for (BlockEdge *edge : b->ins)
        if (const Value *in = edge->operands[v->number]->get(); candidates.count(in))
          wide.push_back(in);
  }
  return candidates;
}

TargetRegAlloc::TargetRegAlloc(MIFunction &f, const RegisterMoves &moves, ArrayRef<PhysReg> reserved)
    : f(f), moves(moves), scalars(findScalars(moves, f)) {
  for (PhysReg reg : reserved) {
    unallocatable |= getUnits(reg);
    unallocatable_modeled.push_back(reg);
  }
  // What allocation hands out, to measure the room of a loop in.
  pressure_banks = {{getClassUnits(moves.general_class) & ~unallocatable}, {getClassUnits(moves.vector_class)}};
}

// Of the values that are read only as 32 bits an argument becomes a narrow
// value, and a result goes into moves, since its type says what its instruction
// writes.
void TargetRegAlloc::narrowValues() {
  for (const Value *v : findNarrowReads(moves, f)) {
    if (isa<Block>(v->owner))
      const_cast<Value *>(v)->type.sub_reg = sub_32bit;
    else
      narrow.insert(v);
  }
}

Value &TargetRegAlloc::makeCopy(Operation &before, Value &v, unsigned reg_class) {
  const MOpcode opcode = isVector(moves, v) ? moves.move_vector : isNarrowMove(v) ? moves.move32 : moves.move64;
  Operation &op = buildOperation(f, opcode, {&v});
  Constraint &result = op.results[0]->type;
  // Not every register of the class keeps all of a vector during a call.
  if (reg_class == no_class && isVector(moves, v))
    reg_class = getCopyClass(v);
  if (reg_class != no_class && isSubClass(reg_class, result.reg_class))
    result.reg_class = reg_class;
  insertBefore(before, op);
  return *op.results[0];
}

unsigned TargetRegAlloc::getCopyClass(const Value &v) {
  // An argument or the result of a call can have 128 bits. The caller's value of v8 to v15 on AArch64 has 64.
  if (v.type.kind == Constraint::FixedReg && contains(moves.whole_vector_class, v.type.reg) && !scalars.lookup(&v))
    return moves.whole_vector_class;
  return mir::getCopyClass(moves, v);
}

Value &TargetRegAlloc::rematerialize(Operation &before, Value &v) {
  Operation &clone = f.cloneOperation(*v.getDefiningOperation());
  Value &result = *clone.results[v.number];
  result.type.reg = 0;
  insertBefore(before, clone);
  return result;
}

StackObject &TargetRegAlloc::makeSpillSlot(const Value &v) {
  // The whole register as it is modeled, the upper lanes of a vector register
  // included unless it holds a scalar; a general purpose value that is read
  // only narrow takes 4 bytes.
  bool is_vector = isVector(moves, v);
  uint64_t size = is_vector ? 16 : isNarrowMove(v) && !whole.contains(&v) ? 4 : 8;
  if (unsigned bits = scalars.lookup(&v))
    size = bits / 8;
  StackObject &slot = f.createStackObject(size, size);
  slot.is_spill_slot = true;
  if (is_vector)
    vector_slots.insert(&slot);
  return slot;
}

// The size of the slot says how much is stored: one of 4 bytes belongs to a
// narrow value, and whatever else is stored there carries its bits.
Value &TargetRegAlloc::spill(Operation &before, Value &v, StackObject &slot) {
  const RegisterMoves::Access &access = accessOf(isVector(moves, v), slot.size);
  AddressMode mode = getSlotAddress(slot);
  Operation &op = buildOperation(f, access.store, {&v}, &getFrameState(), &mode);
  insertBefore(before, op);
  return *op.results[op.name->findSpec(OperandSpec::WriteState)->index];
}

Value &TargetRegAlloc::reload(Operation &before, StackObject &slot) {
  const RegisterMoves::Access &access = accessOf(vector_slots.contains(&slot), slot.size);
  // The order of instructions is final, so the load depends on the frame
  // alone, not on the store that filled the slot.
  AddressMode mode = getSlotAddress(slot);
  Operation &op = buildOperation(f, access.load, {}, &getFrameState(), &mode);
  insertBefore(before, op);
  return *op.results[op.name->findSpec(OperandSpec::WriteRegister)->index];
}

bool TargetRegAlloc::classify(const Operation &op, ValueTransfer &transfer) {
  const OperationName &name = *op.name;
  auto source = [&] {
    return find_if(name.specs,
                   [](const OperandSpec &s) { return s.kind == OperandSpec::ReadRegister && s.mc_operand >= 0; })
        ->index;
  };
  auto result = [&] { return name.findSpec(OperandSpec::WriteRegister)->index; };
  transfer = ValueTransfer();
  if (name.opcode == moves.move32 || name.opcode == moves.move64 || name.opcode == moves.move_vector) {
    transfer.bits = name.opcode == moves.move32 ? 32 : 0;
    transfer.kind = ValueTransfer::Move;
    transfer.moves.push_back({source(), result()});
    return true;
  }
  for (const RegisterMoves::Access &x : moves.accesses) {
    if (name.opcode != x.load && name.opcode != x.store)
      continue;
    // All of a general-purpose or of a vector register.
    transfer.bits = x.size == (x.is_vector ? 16 : 8) ? 0 : 8 * x.size;
    transfer.kind = name.opcode == x.load ? ValueTransfer::SlotLoad : ValueTransfer::SlotStore;
    transfer.slot = getSpillSlot(op);
    if (name.opcode == x.load)
      transfer.moves.push_back({0, result()});
    else
      transfer.moves.push_back({source(), 0});
    return transfer.slot;
  }
  return false;
}

unsigned TargetRegAlloc::getWrittenClass(const Value &v) {
  for (const OperandSpec &spec : v.getDefiningOperation()->name->specs)
    if (spec.kind == OperandSpec::WriteRegister && spec.index == int(v.number))
      return makeConstraint(spec).reg_class;
  unreachable("the opcode declares no register for this result");
}

Constraint TargetRegAlloc::getStandInType(const Value &v, unsigned reg_class) {
  Constraint type = RegAllocTarget::getStandInType(v, reg_class);
  if (narrow.contains(&v))
    type.sub_reg = sub_32bit;
  return type;
}

unsigned TargetRegAlloc::getValueBits(const Value &v) {
  if (unsigned bits = scalars.lookup(&v))
    return bits;
  return v.type.isRegister() ? getSubRegBits(v.type.sub_reg) : 0;
}

// A 32-bit move clears the upper half.
unsigned TargetRegAlloc::getMovedBits(const Value &v) {
  return isNarrow(v) && !clearsUpperHalf(v) ? 0 : getValueBits(v);
}

unsigned TargetRegAlloc::getOperandBits(const Operation &op, unsigned index) {
  return mir::getOperandBits(moves, *op.operands[index]);
}

bool TargetRegAlloc::isNarrowMove(const Value &v) const { return narrow.contains(&v) || isNarrow(v); }

// Copies for the operands of a smaller class.
void TargetRegAlloc::constrainClasses(unsigned min_registers) {
  constrainOperandClasses(
      f, [&](Operation &before, Value &v, unsigned reg_class) -> Value & { return makeCopy(before, v, reg_class); },
      [&](const Value &v) { return getCopyClass(v); }, unallocatable, min_registers);
}

unsigned getStoredBytes(const RegisterMoves &moves, const Operation &op) {
  for (const RegisterMoves::Access &x : moves.accesses)
    if (op.name->opcode == x.store || (x.store_constant != MOpcode::NONE && op.name->opcode == x.store_constant))
      return getSpillSlot(op) ? x.size : 0;
  return 0;
}
} // namespace lamvil::mir
