//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Reading memory in the instruction that uses the value: the memory form of an
// instruction in place of a load into a register and the register form.
//
// * A constant from the constant pool that placement left in the block of its
//   only reader becomes that reader's memory operand, `paddd .Lconst(%rip)`
//   in place of a `movups` to a register. One that several instructions read,
//   or that left a loop, stays in its register. A scalar constant is also read
//   from memory by all its readers in loops that clobber every XMM register,
//   where a register could not keep it anyway.
// * A load whose only reader is an integer comparison in its block is read by
//   the comparison, which CSE makes possible where it merges the comparisons
//   of several blocks into one.
//
//===----------------------------------------------------------------------===//

#include "Machine/Analysis.h"
#include "Machine/IdMap.h"
#include "Target/X86/X86.h"

namespace lamvil::mir {
// The register sources an opcode names, in the order of the instruction.
static SmallVector<const OperandSpec *, 4> explicitSources(const OperationName &name) {
  SmallVector<const OperandSpec *, 4> sources;
  for (const OperandSpec &spec : name.specs)
    if (spec.kind == OperandSpec::ReadRegister && spec.mc_operand >= 0)
      sources.push_back(&spec);
  return sources;
}

namespace {
struct MemoryForm {
  const OperationName *name = nullptr;
  // What it reads at the address.
  unsigned bits = 0;
};
} // namespace

// The form of name that reads register source Source, the last one, from memory
// instead.
static MemoryForm getMemoryForm(const OperationName &name, const OperandSpec &source) {
  if (name.folded == MOpcode::NONE || source.is_fixed_reg || explicitSources(name).back() != &source)
    return {};
  return {&getOperation(name.folded), getClassSizeInBits(source.reg_or_class)};
}

static const OperandSpec *sourceSpec(const OperationName &name, unsigned index) {
  for (const OperandSpec &spec : name.specs)
    if (spec.kind == OperandSpec::ReadRegister && spec.index == int(index))
      return &spec;
  return nullptr;
}

// The form of op that reads its operand index from memory instead, alone.
static MemoryForm getMemoryForm(const Operation &op, unsigned index) {
  // Folding one of two reads would still need the register for the other.
  const Value *v = op.operands[index]->get();
  if (count_if(op.operands, [&](const Operand *o) { return o->get() == v; }) > 1)
    return {};
  const OperandSpec *source = sourceSpec(*op.name, index);
  return source ? getMemoryForm(*op.name, *source) : MemoryForm();
}

template <typename PredicateT>
static SmallVector<const OperandSpec *, 8> specsByIndex(const OperationName &name, PredicateT predicate) {
  SmallVector<const OperandSpec *, 8> specs;
  for (const OperandSpec &spec : name.specs)
    if (spec.index >= 0 && predicate(spec.kind))
      specs.push_back(&spec);
  return specs;
}

static bool isRead(OperandSpec::KindTy kind) {
  return kind == OperandSpec::ReadState || kind == OperandSpec::ReadRegister;
}

static bool isWrite(OperandSpec::KindTy kind) {
  return kind == OperandSpec::WriteState || kind == OperandSpec::AntiDependencyState ||
         kind == OperandSpec::WriteRegister;
}

// The comparison of memory with zero that sets the flags of a register tested
// against itself; NONE for any other opcode.
static MOpcode selfTestFold(MOpcode opcode) {
  switch (opcode) {
  case MOpcode::TEST8rr:
    return MOpcode::CMP8mi;
  case MOpcode::TEST16rr:
    return MOpcode::CMP16mi;
  case MOpcode::TEST32rr:
    return MOpcode::CMP32mi;
  case MOpcode::TEST64rr:
    return MOpcode::CMP64mi32;
  default:
    return MOpcode::NONE;
  }
}

Operation *foldX86Operand(Operation &op, unsigned index, const ConstantAddress &address, Value &state,
                          DenseMap<unsigned, unsigned> *moved) {
  // A register tested against itself is read from memory once.
  const Value *v = op.operands[index]->get();
  bool self_test = selfTestFold(op.name->opcode) != MOpcode::NONE &&
                   count_if(op.operands, [&](const Operand *o) { return o->get() == v; }) > 1;
  MemoryForm form;
  if (self_test)
    form = {&getOperation(selfTestFold(op.name->opcode)),
            getClassSizeInBits(sourceSpec(*op.name, index)->reg_or_class)};
  else
    form = getMemoryForm(op, index);
  if (!form.name)
    return nullptr;
  // A slot of a narrow value holds no more than its bytes.
  if (address.object && form.bits > 8 * address.object->size)
    return nullptr;

  const OperationName &reg_form = *op.name, &memory = *form.name;
  MIFunction &f = op.getFunction();
  Operation &fresh = f.createOperation(memory);
  // The comparison of a self-test reads no register and compares with zero.
  const OperandSpec *folded_spec = nullptr;
  SmallVector<const OperandSpec *, 4> sources;
  if (!self_test) {
    folded_spec = sourceSpec(reg_form, index);
    sources = explicitSources(reg_form);
    sources.erase(find(sources, folded_spec));
  }
  for (const OperandSpec &spec : memory.specs) {
    if (spec.kind == OperandSpec::Address) {
      AddressMode &mode = fresh.props[spec.field].address;
      mode.has_address = true;
      mode.address = address;
    } else if (!self_test && spec.field >= 0 && spec.mc_operand >= 0) {
      fresh.props[spec.field] = op.props[reg_form.findMCOperand(spec.mc_operand)->field];
    }
  }
  // The register form has a state, as its last operand and result, if it must stay in order with accesses to the
  // floating-point environment.
  const bool is_ordered = op.results.back()->type.isState();
  unsigned next_source = 0;
  for (const OperandSpec *spec : specsByIndex(memory, isRead)) {
    if (spec->kind == OperandSpec::ReadState) {
      fresh.addOperand(Constraint::state(), is_ordered ? op.operands.back()->get() : &state);
      continue;
    }
    const OperandSpec *source;
    if (spec->mc_operand >= 0) {
      source = sources[next_source++];
    } else {
      source = find_if(reg_form.specs, [&](const OperandSpec &s) {
        return s.kind == OperandSpec::ReadRegister && s.mc_operand < 0 && s.reg_or_class == spec->reg_or_class;
      });
    }
    const Operand &old = *op.operands[source->index];
    Operand &o = fresh.addOperand(makeConstraint(*spec), old.get());
    if (moved)
      (*moved)[source->index] = o.number;
  }
  SmallVector<const OperandSpec *, 8> old_results =
      specsByIndex(reg_form, [](OperandSpec::KindTy kind) { return kind == OperandSpec::WriteRegister; });
  unsigned next_result = 0;
  for (const OperandSpec *spec : specsByIndex(memory, isWrite)) {
    const bool is_state = spec->kind != OperandSpec::WriteRegister;
    if (is_state && !is_ordered) {
      fresh.addResult(Constraint::state());
      continue;
    }
    Value *result = is_state ? op.results.back() : op.results[old_results[next_result++]->index];
    result->owner = &fresh;
    result->number = fresh.results.size();
    fresh.results.push_back(f.alloc, result);
    if (result->type.kind == Constraint::RegClass)
      result->type.tied_to = spec->tied_to;
    if (spec->tied_to >= 0)
      fresh.operands[spec->tied_to]->c.tied_to = result->number;
  }
  insertBefore(op, fresh);
  takePlace(fresh, op);
  op.results.clear();
  removeOperation(op);
  return &fresh;
}

// What a whole load from the constant pool reads: the access in bits and
// whether it is a scalar; 0 for any other operation.
static unsigned poolLoadBits(const Operation &load, bool &scalar) {
  scalar = false;
  switch (load.name->opcode) {
  case MOpcode::MOVSSrm_alt:
    scalar = true;
    return 32;
  case MOpcode::MOVSDrm_alt:
    scalar = true;
    return 64;
  case MOpcode::MOVUPSrm:
    return 128;
  default:
    return 0;
  }
}

static bool isConstantMemory(const ConstantAddress &address) {
  return address.symbol_kind == ConstantAddress::Global || address.symbol_kind == ConstantAddress::Constant;
}

// The address that a whole load from the constant pool reads, in the arbitrary
// state, with the access in bits and whether it is a scalar; null for any
// other operation.
static const AddressMode *getPoolRead(const Operation &load, unsigned &bits, bool &scalar) {
  bits = poolLoadBits(load, scalar);
  if (!bits || load.operands.size() != 1 || !isArbitrary(load.operands[0]->get()))
    return nullptr;
  const AddressMode &mode = load.props[load.name->findSpec(OperandSpec::Address)->field].address;
  if (!mode.has_address || !isConstantMemory(mode.address) || mode.base != -1 || mode.index != -1)
    return nullptr;
  return &mode;
}

// The blocks whose innermost loop holds an operation that overwrites every
// XMM register, itself or in a loop within.
static DenseSet<const Block *> clobberingLoopBlocks(const MIFunction &f, const LoopTree &lt) {
  auto clobbers_bank = [&](const Operation &op) { return contains(getClobberedUnits(op), getClassUnits(X86::VR128)); };
  DenseSet<const Block *> result;
  DenseSet<const Loop *> affected;
  for (Block *b : f.blocks) {
    if (none_of(b->operations, [&](const Operation *op) { return clobbers_bank(*op); }))
      continue;
    for (const Loop *l = lt.getLoopFor(*b); l->parent && affected.insert(l).second;)
      l = l->parent;
  }
  if (!affected.empty())
    for (Block *b : lt.getBlocks(lt.getRoot()))
      if (affected.count(lt.getLoopFor(*b)))
        result.insert(b);
  return result;
}

// The readers of the scalar constant result if each can read bits of memory
// in its place: one per block, and none that would widen the read.
static bool scalarPoolReaders(const Value &result, unsigned bits, SmallVectorImpl<Operand *> &readers) {
  DenseSet<const Block *> blocks;
  for (Operand &use : result.uses()) {
    Operation *reader = use.getOperation();
    if (!reader || reader->hasTrait(Trait::Unscheduled) || !blocks.insert(reader->parent).second)
      return false;
    MemoryForm form = getMemoryForm(*reader, use.number);
    if (!form.name || form.bits != bits || use.c.kind != Constraint::RegClass || use.c.sub_reg)
      return false;
    readers.push_back(&use);
  }
  return !readers.empty();
}

void foldConstantLoads(MIFunction &f, const LoopTree &lt) {
  std::optional<DenseSet<const Block *>> clobbering;
  SmallVector<Operand *, 4> readers;
  for (Block *b : f.blocks) {
    SmallVector<Operation *, 32> operations(b->operations.begin(), b->operations.end());
    for (Operation *load : operations) {
      bool scalar;
      unsigned bits;
      // The pool is read in the arbitrary state, as its readers then are, so
      // nothing leaves the state chain.
      const AddressMode *read = getPoolRead(*load, bits, scalar);
      if (!read)
        continue;
      const AddressMode &mode = *read;
      Value &state = *load->operands[0]->get();
      Value &result = *load->results[load->name->findSpec(OperandSpec::WriteRegister)->index];
      if (any_of(load->results, [&](const Value *r) { return r != &result && r->hasUses(); }))
        continue;
      if (scalar) {
        readers.clear();
        if (!scalarPoolReaders(result, bits, readers))
          continue;
        bool local = readers.size() == 1 && readers[0]->getOperation()->parent == b;
        if (!local) {
          if (!clobbering)
            clobbering = clobberingLoopBlocks(f, lt);
          if (any_of(readers, [&](const Operand *use) { return !clobbering->count(use->getOperation()->parent); }))
            continue;
        }
        for (Operand *use : readers) {
          [[maybe_unused]] Operation *folded = foldX86Operand(*use->getOperation(), use->number, mode.address, state);
          assert(folded && "a reader that scalarPoolReaders() accepted");
        }
      } else {
        Operand *use = result.getSingleUse();
        if (!use || !use->getOperation() || use->getOperation()->parent != b ||
            use->getOperation()->hasTrait(Trait::Unscheduled))
          continue;
        Operation *folded = foldX86Operand(*use->getOperation(), use->number, mode.address, state);
        if (!folded)
          continue;
      }
      removeOperation(*load);
    }
  }
}

bool isX86ConstantPoolLoad(const Operation &op) {
  unsigned bits;
  bool scalar;
  return getPoolRead(op, bits, scalar);
}

// The address that a load of an argument from its incoming stack slot reads,
// if it depends on the frame alone, with the access in bits; null for any
// other operation.
static const AddressMode *getArgumentRead(const Operation &load, unsigned &bits) {
  switch (load.name->opcode) {
  case MOpcode::MOVSSrm_alt:
    bits = 32;
    break;
  case MOpcode::MOV64rm:
  case MOpcode::MOVSDrm_alt:
    bits = 64;
    break;
  case MOpcode::MOVUPSrm:
    bits = 128;
    break;
  default:
    return nullptr;
  }
  if (load.operands.empty() || !all_of(load.operands, [](const Operand *o) { return isFrameReady(o->get()); }))
    return nullptr;
  const AddressMode &mode = load.props[load.name->findSpec(OperandSpec::Address)->field].address;
  if (!mode.has_address || mode.address.offset != 0 || mode.base != -1 || mode.index != -1 || !mode.address.object ||
      !mode.address.object->has_incoming_offset)
    return nullptr;
  return &mode;
}

// The bits that the memory form of op reads in place of its operand index,
// read alone; 0 where there is none or the operand reads a part of its value,
// but for low_part, which admits a low part: it is at the start of the bytes.
static unsigned getMemoryFormBits(const Operation &op, unsigned index, bool low_part = false) {
  MemoryForm form = getMemoryForm(op, index);
  const Constraint &c = op.operands[index]->c;
  if (!form.name || c.kind != Constraint::RegClass || (c.sub_reg && !low_part))
    return 0;
  return form.bits;
}

Operation *foldX86Constant(Operation &op, unsigned index, const Value &constant, DenseMap<unsigned, unsigned> &moved) {
  const Operation *load = constant.getDefiningOperation();
  if (!load)
    return nullptr;
  unsigned bits;
  bool scalar;
  const AddressMode *read = getPoolRead(*load, bits, scalar);
  if (read) {
    // Exactly the entry.
    if (getMemoryFormBits(op, index) != bits)
      return nullptr;
  } else {
    read = getArgumentRead(*load, bits);
    if (!read)
      return nullptr;
    // No more than the load reads; fewer bits are the low part.
    unsigned form = getMemoryFormBits(op, index, /*low_part=*/true);
    if (!form || form > bits)
      return nullptr;
  }
  return foldX86Operand(op, index, read->address, *load->operands[0]->get(), &moved);
}

bool foldsX86Reload(const Operation &op, unsigned index) {
  const Value *v = op.operands[index]->get();
  if (count_if(op.operands, [&](const Operand *o) { return o->get() == v; }) > 1)
    return selfTestFold(op.name->opcode) != MOpcode::NONE;
  if (!getMemoryForm(op, index).name) {
    // An integer comparison reads its other operand from memory once its
    // operands are swapped, and so does a commutative operation, whose first
    // operand is tied.
    SmallVector<std::pair<unsigned, unsigned>, 2> swaps;
    getX86Commutations(op, swaps);
    if (swaps.empty())
      return false;
    auto [index0, index1] = swaps[0];
    if (isX86IntegerComparison(op.name->opcode))
      return index == index0 || index == index1;
    return index == index0 && isX86TiedCommutative(*op.name) && getMemoryForm(op, index1).name;
  }
  return true;
}

bool foldsX86WholeRegister(const OperationName &name) {
  if (name.opcode == MOpcode::TEST64rr)
    return true;
  if (name.folded == MOpcode::NONE)
    return false;
  return any_of(explicitSources(name),
                [&](const OperandSpec *source) { return getMemoryForm(name, *source).bits == 64; });
}

// The load of its exact width and the register form of a commutative
// instruction that overwrites its register source and reads the other from
// memory.
static std::pair<MOpcode, MOpcode> unfoldCommutative(MOpcode opcode) {
#define UNFOLD(Name, Load)                                                                                             \
  case MOpcode::Name##rm:                                                                                              \
    return {MOpcode::Load, MOpcode::Name##rr};
  switch (opcode) {
    UNFOLD(ADD32, MOV32rm)
    UNFOLD(ADD64, MOV64rm)
    UNFOLD(AND32, MOV32rm)
    UNFOLD(AND64, MOV64rm)
    UNFOLD(OR32, MOV32rm)
    UNFOLD(OR64, MOV64rm)
    UNFOLD(XOR32, MOV32rm)
    UNFOLD(XOR64, MOV64rm)
    UNFOLD(IMUL32, MOV32rm)
    UNFOLD(IMUL64, MOV64rm)
    UNFOLD(ADDSS, MOVSSrm_alt)
    UNFOLD(ADDSD, MOVSDrm_alt)
    UNFOLD(MULSS, MOVSSrm_alt)
    UNFOLD(MULSD, MOVSDrm_alt)
    UNFOLD(ANDPS, MOVUPSrm)
    UNFOLD(ORPS, MOVUPSrm)
    UNFOLD(XORPS, MOVUPSrm)
  default:
    return {MOpcode::NONE, MOpcode::NONE};
  }
#undef UNFOLD
}

void unfoldX86TiedReads(MIFunction &f, const Liveness &live) {
  SmallVector<Operation *, 8> unfold;
  IdSet read_later(f.getNumValueIds());
  for (Block *b : f.blocks) {
    read_later.clear();
    for (Operation *op : reverse(b->operations)) {
      if (unfoldCommutative(op->name->opcode).first != MOpcode::NONE) {
        const Value *tied = nullptr;
        for (const OperandSpec &spec : op->name->specs)
          if (spec.kind == OperandSpec::ReadRegister && spec.mc_operand >= 0)
            tied = op->operands[spec.index]->get();
        if (tied && (read_later.contains(tied) || live.isLiveOut(*b, *tied)))
          unfold.push_back(op);
      }
      for (const Operand *o : op->operands)
        read_later.insert(o->get());
    }
  }
  for (Operation *op : unfold) {
    auto [load_opcode, register_opcode] = unfoldCommutative(op->name->opcode);
    const OperationName &name = *op->name;
    const AddressMode &mode = op->props[name.findSpec(OperandSpec::Address)->field].address;
    auto get_value = [&](int index) { return index >= 0 ? op->operands[index]->get() : nullptr; };
    Value *other = nullptr;
    for (const OperandSpec &spec : name.specs)
      if (spec.kind == OperandSpec::ReadRegister && spec.mc_operand >= 0)
        other = get_value(spec.index);
    Operation &load = buildOperation(f, load_opcode, {}, get_value(name.findSpec(OperandSpec::ReadState)->index), &mode,
                                     get_value(mode.base), get_value(mode.index));
    Operation &compute = buildOperation(f, register_opcode, {load.results[1], other});
    insertBefore(*op, load);
    insertBefore(*op, compute);
    // The state first, then what the register form has as well.
    op->results[0]->replaceAllUsesWith(*load.results[0]);
    for (unsigned i = 0, e = compute.results.size(); i != e; ++i) {
      op->results[i + 1]->replaceAllUsesWith(*compute.results[i]);
      f.addTwin(*op->results[i + 1], *compute.results[i]);
    }
    load.loc = op->loc, compute.loc = op->loc;
    removeOperation(*op);
  }
}

Operation *foldX86Lea(Operation &op, unsigned index, const ConstantAddress &address, Value &state,
                      ArrayRef<unsigned> dying, bool flags_live_on, DenseMap<unsigned, unsigned> &moved) {
  MOpcode add;
  switch (op.name->opcode) {
  case MOpcode::LEA64_32r:
    add = MOpcode::ADD32rm;
    break;
  case MOpcode::LEA64r:
    add = MOpcode::ADD64rm;
    break;
  default:
    return nullptr;
  }
  const AddressMode &lea = op.props[op.name->findSpec(OperandSpec::Address)->field].address;
  // The sum of two registers and nothing else.
  if (op.operands.size() != 2 || op.results.size() != 1 || index > 1 ||
      !((lea.base == 0 && lea.index == 1) || (lea.base == 1 && lea.index == 0)) || lea.scale != 0 ||
      lea.segment != Segment::None ||
      (lea.has_address && (lea.address.offset != 0 || lea.address.symbol_kind != ConstantAddress::NoSymbol)))
    return nullptr;
  // The addition overwrites the other register, which has to die here, and
  // the flags, which the address computation left alone.
  unsigned other = 1 - index;
  Value *kept = op.operands[other]->get();
  if (!is_contained(dying, other) || kept == op.operands[index]->get())
    return nullptr;
  unsigned bytes = add == MOpcode::ADD64rm ? 8 : 4;
  if ((address.object && bytes > address.object->size) || flags_live_on)
    return nullptr;
  AddressMode mode;
  mode.has_address = true;
  mode.address = address;
  MIFunction &f = op.getFunction();
  Operation &fresh = buildOperation(f, add, {kept}, &state, &mode);
  for (const OperandSpec &spec : fresh.name->specs) {
    if (spec.kind == OperandSpec::ReadRegister && spec.mc_operand >= 0)
      moved[other] = spec.index;
    // The sum keeps its identity.
    if (spec.kind != OperandSpec::WriteRegister || spec.tied_to < 0)
      continue;
    Value *sum = op.results[0];
    sum->owner = &fresh;
    sum->number = spec.index;
    sum->type.tied_to = spec.tied_to;
    fresh.results[spec.index] = sum;
  }
  insertBefore(op, fresh);
  takePlace(fresh, op);
  op.results.clear();
  removeOperation(op);
  return &fresh;
}

bool isX86IntegerComparison(MOpcode opcode) {
  switch (opcode) {
  case MOpcode::CMP8rr:
  case MOpcode::CMP16rr:
  case MOpcode::CMP32rr:
  case MOpcode::CMP64rr:
    return true;
  default:
    return false;
  }
}

// What a memory operand that reads bits bits of constant memory alone reads:
// an entry of the pool, or the start of the incoming slot of an argument, of
// which fewer bits are the low part.
static bool getConstantKey(const AddressMode &mode, unsigned bits, ConstantKey &key) {
  if (!mode.has_address || mode.base != -1 || mode.index != -1)
    return false;
  const ConstantAddress &address = mode.address;
  key = ConstantKey();
  if (address.object) {
    key.slot = address.object;
    return address.object->has_incoming_offset && address.offset == 0;
  }
  key.kind = address.symbol_kind;
  key.symbol = address.symbol;
  key.offset = address.offset;
  key.size = bits;
  return isConstantMemory(address);
}

bool getX86ConstantRead(const Operation &op, ConstantKey &key) {
  unsigned bits;
  bool scalar;
  const AddressMode *mode = getPoolRead(op, bits, scalar);
  if (!mode)
    mode = getArgumentRead(op, bits);
  return mode && getConstantKey(*mode, bits, key);
}

void getX86ReplacementOperands(const OperationName &original, const Operation &op,
                               std::vector<std::vector<OperandSource>> &mappings) {
  const OperationName &memory = *op.name;
  const OperandSpec *address = memory.findSpec(OperandSpec::Address);
  if (!address)
    return;
  // The memory operand, which reads bits bits.
  auto get_read = [&](unsigned bits, OperandSource &read) {
    read.bits = bits;
    read.slot = getSpillSlot(op);
    read.kind = read.slot ? OperandSource::SlotRead : OperandSource::ConstantRead;
    return read.slot || getConstantKey(op.props[address->field].address, bits, read.key);
  };
  auto from_register = [](const OperandSpec &spec) {
    OperandSource source;
    source.kind = OperandSource::Operand;
    source.index = spec.index;
    return source;
  };
  MOpcode original_opcode = original.opcode, opcode = memory.opcode;
  SmallVector<const OperandSpec *, 4> sources = explicitSources(original);
  SmallVector<const OperandSpec *, 4> memory_sources = explicitSources(memory);
  OperandSource read;

  // The two registers of the address computation, either of them from the
  // slot.
  if ((original_opcode == MOpcode::LEA64_32r && opcode == MOpcode::ADD32rm) ||
      (original_opcode == MOpcode::LEA64r && opcode == MOpcode::ADD64rm)) {
    if (!get_read(opcode == MOpcode::ADD32rm ? 32 : 64, read))
      return;
    OperandSource kept = from_register(*memory_sources[0]);
    mappings.push_back({read, kept});
    mappings.push_back({kept, read});
    return;
  }
  // Both operands of the test read the one value, which the comparison
  // with zero reads once.
  if (selfTestFold(original_opcode) == opcode) {
    const Property &zero = op.props[memory.findSpec(OperandSpec::Immediate)->field];
    if (!zero.is_address && zero.integer == 0 && get_read(getClassSizeInBits(sources[0]->reg_or_class), read))
      mappings.push_back({read, read});
    return;
  }

  unsigned count = 0;
  for (const OperandSpec &spec : original.specs)
    if (isRead(spec.kind))
      count = std::max(count, unsigned(spec.index + 1));
  // An implicit register is read where the memory form reads it.
  std::vector<OperandSource> implicit(count);
  for (const OperandSpec &spec : original.specs) {
    if (spec.kind != OperandSpec::ReadRegister || spec.mc_operand >= 0)
      continue;
    for (const OperandSpec &other : memory.specs)
      if (other.kind == OperandSpec::ReadRegister && other.mc_operand < 0 && other.reg_or_class == spec.reg_or_class &&
          other.is_fixed_reg == spec.is_fixed_reg)
        implicit[spec.index] = from_register(other);
  }
  // Folded is read from memory, and the register sources of the memory form
  // read others in their order.
  auto add = [&](const OperandSpec &folded, ArrayRef<const OperandSpec *> others) {
    if (others.size() != memory_sources.size() || !get_read(getClassSizeInBits(folded.reg_or_class), read))
      return;
    std::vector<OperandSource> mapping = implicit;
    mapping[folded.index] = read;
    for (unsigned i = 0; i != others.size(); ++i)
      mapping[others[i]->index] = from_register(*memory_sources[i]);
    mappings.push_back(mapping);
    // Allocation swaps the operands of a comparison whose readers have the
    // conditions for it, and a tied operand, to fold the other one.
    if (isX86IntegerComparison(original_opcode)) {
      const OperandSpec *flags = find_if(memory.specs, [](const OperandSpec &s) {
        return s.kind == OperandSpec::WriteRegister && s.is_fixed_reg && s.reg_or_class == X86::EFLAGS;
      });
      if (!swapX86ConditionsOfReaders(*op.results[flags->index],
                                      /*apply=*/false))
        return;
    } else if (!isX86TiedCommutative(original) &&
               // With the condition negated.
               original_opcode != MOpcode::CMOV32rr && original_opcode != MOpcode::CMOV64rr) {
      return;
    }
    std::swap(mapping[sources[0]->index], mapping[sources[1]->index]);
    mappings.push_back(mapping);
  };

  for (const OperandSpec *folded : sources) {
    if (getMemoryForm(original, *folded).name != &memory)
      continue;
    SmallVector<const OperandSpec *, 4> others(sources);
    others.erase(find(others, folded));
    add(*folded, others);
  }
}
} // namespace lamvil::mir
