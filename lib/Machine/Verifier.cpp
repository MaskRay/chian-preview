//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The checks that need neither dominance nor liveness: the links of the
// graph, each operation against what its opcode declares, register
// constraints and ties, terminators and their edges.
//
//===----------------------------------------------------------------------===//

#include "Machine/IdMap.h"
#include "Machine/MIRText.h"
#include "Machine/Passes.h"

namespace lamvil::mir {
namespace {
class Verifier {
  const MIFunction &f;
  bool registers_assigned;
  DenseSet<const Block *> blocks_of_function;
  std::string problem;
  // Where the checks are, for the message.
  const Block *current_block = nullptr;
  const Operation *current_operation = nullptr;
  DenseMap<const Value *, DenseSet<const Operand *>> long_use_lists;

public:
  explicit Verifier(const MIFunction &f)
      : f(f), registers_assigned(f.hasProperty(FunctionProperty::RegistersAssigned)) {}
  std::string run();

private:
  void error(const std::string &message) {
    if (!problem.empty())
      return;
    if (current_block)
      problem = "bb" + str(current_block->number) + ": ";
    if (current_operation)
      problem += "`" + describe(*current_operation) + "`: ";
    problem += message;
  }
  std::string className(unsigned reg_class) const { return getClassName(reg_class); }
  std::string regName(unsigned reg) const { return f.register_names[reg]; }
  bool sharesMember(unsigned class_a, unsigned class_b) const {
    return any_of(getMembers(class_a), [&](PhysReg reg) { return contains(class_b, reg); });
  }
  bool hasUse(const Value &v, const Operand &o) {
    if (v.getNumUses() <= 8) {
      for (Operand &use : v.uses())
        if (&use == &o)
          return true;
      return false;
    }
    // A long list is walked once, not once per operand.
    auto [it, inserted] = long_use_lists.try_emplace(&v);
    if (inserted)
      for (Operand &use : v.uses())
        it->second.insert(&use);
    return it->second.contains(&o);
  }
  void checkValueType(const Value &v);
  void checkOperandConstraint(const Operand &o);
  void checkSpecConstraint(const std::string &what, const Constraint &c, const RegUnits &expected);
  void checkSpecs(const Operation &op);
  void checkTies(const Operation &op);
  void checkOperation(const Block &b, const Operation &op, bool is_last);
  void checkEdgeOperand(const Value &argument, const Value &v);
  void checkLandingPad(const Block &b);
  void checkEdges(const Block &b);
  void checkControlFlow(const Block &b);
  void checkBlock(const Block &b, bool is_exit);
  void checkDominance();
  void checkRegisterLifetimes();
};
} // namespace

void Verifier::checkValueType(const Value &v) {
  const Constraint &type = v.type;
  switch (type.kind) {
  case Constraint::None:
    error("a value has no type");
    break;
  case Constraint::State:
    break;
  case Constraint::FixedReg:
    break;
  case Constraint::RegClass:
    if (!type.reg) {
      if (registers_assigned && !isArbitrary(&v))
        error("no register assigned");
      break;
    }
    if (!contains(type.reg_class, type.reg))
      error("register " + regName(type.reg) + " is not a member of " + className(type.reg_class));
    break;
  }
}

void Verifier::checkOperandConstraint(const Operand &o) {
  const Value &v = *o.get();
  const Constraint &c = o.c;
  const Constraint &type = v.type;
  // An arbitrary value has no register: emission reads any that the operand
  // allows.
  unsigned reg = type.assignedReg();
  auto check_register_value = [&] {
    if (!type.isRegister())
      error("value of operand " + str(o.number) + " is not a register value");
    else if (!reg && registers_assigned && !isArbitrary(&v))
      error("no register assigned to the value of operand " + str(o.number));
  };
  switch (c.kind) {
  case Constraint::None:
    error("operand " + str(o.number) + " has no constraint");
    break;
  case Constraint::State:
    if (!type.isState())
      error("expected a state value for operand " + str(o.number));
    break;
  case Constraint::FixedReg:
    check_register_value();
    if (reg && registers_assigned && reg != c.reg)
      error("expected the value of operand " + str(o.number) + " in register " + regName(c.reg) + ", got " +
            regName(reg));
    break;
  case Constraint::RegClass:
    check_register_value();
    // The operand reads the value's register itself, so the value's class and
    // the operand's have a register in common, or a fixed register is a
    // member or part of one.
    if (type.kind == Constraint::RegClass && !sharesMember(type.reg_class, c.reg_class))
      error("value of " + className(type.reg_class) + " read by an operand of " + className(c.reg_class));
    if (type.kind == Constraint::FixedReg && !contains(c.reg_class, type.reg))
      error("value in " + regName(type.reg) + " read by an operand of " + className(c.reg_class));
    if (reg && registers_assigned) {
      if (!contains(c.reg_class, reg))
        error("register " + regName(reg) + " is not a member of " + className(c.reg_class));
    }
    break;
  }
}

// c, of an operand or a result, names registers that share units with what
// the opcode declares.
void Verifier::checkSpecConstraint(const std::string &what, const Constraint &c, const RegUnits &expected) {
  if (!c.isRegister())
    return error(what + " must be a register");
  RegUnits units = c.kind == Constraint::FixedReg ? getUnits(c.reg) : getClassUnits(c.reg_class);
  if (!units.intersects(expected))
    error(what + " is in none of the registers the opcode declares");
}

// Each operand the opcode describes, and each result of it that the operation
// has, is of the kind described. So are the base and index of an address.
// Any other operand, as an argument of a call, is in a fixed register, or is a
// state.
void Verifier::checkSpecs(const Operation &op) {
  SmallVector<bool, 16> described(op.operands.size());
  auto spec_units = [&](const OperandSpec &spec) {
    return spec.is_fixed_reg ? getUnits(spec.reg_or_class) : getClassUnits(spec.reg_or_class);
  };
  for (const OperandSpec &spec : op.name->specs) {
    unsigned index = spec.index;
    switch (spec.kind) {
    case OperandSpec::ReadState:
    case OperandSpec::ReadRegister:
      if (index >= op.operands.size()) {
        error("missing operand " + str(index));
        break;
      }
      described[index] = true;
      if (spec.kind == OperandSpec::ReadRegister)
        checkSpecConstraint("operand " + str(index), op.operands[index]->c, spec_units(spec));
      else if (!op.operands[index]->c.isState())
        error("operand " + str(index) + " must be a state");
      break;
    case OperandSpec::WriteState:
    case OperandSpec::AntiDependencyState:
    case OperandSpec::WriteRegister: {
      if (index >= op.results.size()) {
        error("missing result " + str(index));
        break;
      }
      const Constraint &type = op.results[index]->type;
      if (spec.kind != OperandSpec::WriteRegister) {
        if (!type.isState())
          error("result " + str(index) + " must be a state");
        break;
      }
      checkSpecConstraint("result " + str(index), type, spec_units(spec));
      break;
    }
    case OperandSpec::Address: {
      const PropertyField &field = op.name->fields[spec.field];
      const AddressMode &address = op.props[spec.field].address;
      for (int operand : {address.base, address.index}) {
        if (operand < 0)
          continue;
        if (unsigned(operand) >= op.operands.size()) {
          error("an address refers to operand " + str(operand) + ", which the operation does not have");
          continue;
        }
        described[operand] = true;
        checkSpecConstraint("operand " + str(operand) + " (of an address)", op.operands[operand]->c,
                            getClassUnits(field.reg_class));
      }
      break;
    }
    default:
      break;
    }
  }
  for (unsigned i = 0, e = op.operands.size(); i != e; ++i)
    if (!described[i] && op.operands[i]->c.kind == Constraint::RegClass)
      error("operand " + str(i) +
            " is none the opcode describes, so it must be in a fixed "
            "register");
}

void Verifier::checkTies(const Operation &op) {
  for (Value *result : op.results) {
    int tied = result->type.tied_to;
    if (tied < 0)
      continue;
    if (unsigned(tied) >= op.operands.size())
      return error("result tied_to index is out of range");
    const Operand &o = *op.operands[tied];
    if (o.c.kind == Constraint::FixedReg && result->type.kind == Constraint::FixedReg)
      continue;
    if (o.c.kind != Constraint::RegClass || o.c.tied_to != int(result->number))
      return error("result " + str(result->number) + " is tied to an operand that is not tied to it");
    if (!registers_assigned || !o.get())
      continue;
    unsigned operand_reg = o.get()->type.assignedReg();
    unsigned result_reg = result->type.reg;
    if (operand_reg && result_reg && operand_reg != result_reg)
      error("registers on tied operands do not match: " + regName(operand_reg) + ", " + regName(result_reg));
  }
}

void Verifier::checkOperation(const Block &b, const Operation &op, bool is_last) {
  current_operation = &op;
  if (op.parent != &b)
    error("bad block link");
  if (op.hasTrait(Trait::Terminator) != is_last)
    error(is_last ? "the last operation of a block is not a terminator"
                  : "a terminator must be the last operation of its block");
  for (unsigned i = 0, e = op.results.size(); i != e; ++i) {
    const Value &result = *op.results[i];
    if (result.owner != &op || result.number != i)
      error("bad link or number of result " + str(i));
    for (Operand &use : result.uses())
      if (use.get() != &result)
        error("a use of result " + str(i) + " has another value");
    checkValueType(result);
  }
  for (unsigned i = 0, e = op.operands.size(); i != e; ++i) {
    const Operand &o = *op.operands[i];
    if (o.getOperation() != &op || o.number != i)
      error("bad link or number of operand " + str(i));
    if (!o.get()) {
      error("operand " + str(i) + " has no value");
      continue;
    }
    if (!hasUse(*o.get(), o))
      error("operand " + str(i) + " is missing in the use list");
    checkOperandConstraint(o);
  }
  if (op.name == &GenericOp::state_join) {
    if (op.operands.empty())
      error("g.state_join requires at least one state input");
    for (Operand *o : op.operands)
      if (!o->c.isState())
        error("g.state_join requires state operand constraints");
    if (op.results.size() != 1)
      error("g.state_join requires exactly one state result");
  }
  checkSpecs(op);
  checkTies(op);
  current_operation = nullptr;
}

// What an edge passes to argument. An arbitrary value transfers nothing: the
// argument takes what its register holds.
void Verifier::checkEdgeOperand(const Value &argument, const Value &v) {
  const Constraint &type = argument.type;
  if (isArbitrary(&v))
    return;
  if (type.isState() != v.type.isState())
    return error("an edge passes argument " + str(argument.number) + " a value of another kind");
  if (!type.isRegister())
    return;
  auto units = [&](const Constraint &c) {
    return c.kind == Constraint::FixedReg ? getUnits(c.reg) : getClassUnits(c.reg_class);
  };
  if (!registers_assigned) {
    // The allocator copies a value to another register of the argument's
    // kind, but no copy puts a vector into an integer argument.
    bool both_fixed = type.kind == Constraint::FixedReg && v.type.kind == Constraint::FixedReg;
    if (!both_fixed && !units(type).intersects(units(v.type)))
      error("an edge passes argument " + str(argument.number) + " a value of registers it cannot be copied from");
    return;
  }
  if (!v.type.reg)
    return error("no register assigned to a value that an edge passes");
  unsigned expected = type.reg;
  unsigned actual = v.type.reg;
  if (expected && actual != expected)
    error("an edge passes argument " + str(argument.number) + " in " + regName(actual) + ", expected " +
          regName(expected));
}

// The unwinder lands here from the invoke that ends the only predecessor, on
// the second of its edges, with the arguments in fixed registers set: the
// edge passes exactly those arbitrary values.
void Verifier::checkLandingPad(const Block &b) {
  if (b.ins.size() != 1)
    return error("a landing pad has exactly one predecessor, its invoke");
  const BlockEdge &edge = *b.ins[0];
  ArrayRef<BlockEdge *> outs = edge.source->outs;
  if (outs.size() != 2 || outs[1] != &edge)
    return error("a landing pad is entered by the second edge of its invoke");
  for (unsigned i = 0, e = std::min(b.arguments.size(), edge.operands.size()); i != e; ++i)
    if ((b.arguments[i]->type.kind == Constraint::FixedReg) != isArbitrary(edge.operands[i]->get()))
      error("a landing pad's fixed-register arguments, and only those, are "
            "set by the unwinder");
}

void Verifier::checkEdges(const Block &b) {
  for (BlockEdge *edge : b.ins) {
    if (edge->dest != &b)
      error("an incoming edge has another destination");
    else if (count(edge->source->outs, edge) != 1 || count(b.ins, edge) != 1)
      error("an incoming edge must occur once at each of its ends");
    else if (!blocks_of_function.count(edge->source))
      error("a predecessor is outside the function");
    if (edge->operands.size() != b.arguments.size()) {
      error("an edge from bb" + str(edge->source->number) + " passes " + str(edge->operands.size()) + " values to " +
            str(b.arguments.size()) + " arguments");
      continue;
    }
    for (unsigned i = 0, e = edge->operands.size(); i != e; ++i) {
      const Operand &o = *edge->operands[i];
      if (o.getEdge() != edge || o.number != i)
        error("bad link or number of an edge operand");
      if (!o.get()) {
        error("an edge from bb" + str(edge->source->number) +
              " passes no value to "
              "argument " +
              str(i));
        continue;
      }
      if (!hasUse(*o.get(), o))
        error("an edge operand is missing in the use list");
      checkEdgeOperand(*b.arguments[i], *o.get());
    }
  }
  if (b.props.landing_pad)
    checkLandingPad(b);
  for (BlockEdge *edge : b.outs) {
    if (edge->source != &b)
      error("an outgoing edge has another source");
    else if (count(edge->dest->ins, edge) != 1 || count(b.outs, edge) != 1)
      error("an outgoing edge must occur once at each of its ends");
    else if (!blocks_of_function.count(edge->dest))
      error("a successor is outside the function");
  }
}

void Verifier::checkControlFlow(const Block &b) {
  current_operation = b.getTerminator();
  ControlFlow shape = current_operation->name->shape;
  unsigned num_edges = b.outs.size();
  auto expect_edges = [&](unsigned expected) {
    if (num_edges != expected)
      error("the terminator requires " + str(expected) + " outgoing edges, got " + str(num_edges));
    return num_edges == expected;
  };
  const Block *exit = &f.getExit();
  auto no_edge_to = [&](function_ref<bool(const Block &)> is, const std::string &what) {
    for (const Block *dest : b.successors())
      if (is(*dest))
        error("an edge of the terminator must not lead to " + what);
  };
  auto is_exit = [&](const Block &dest) { return &dest == exit; };
  auto is_landing_pad = [](const Block &dest) { return dest.props.landing_pad; };
  switch (shape) {
  case ControlFlow::None:
    break;
  case ControlFlow::Exit:
    if (expect_edges(1) && b.outs[0]->dest != exit)
      error("an EXIT edge must lead to the function's exit block");
    break;
  case ControlFlow::NoReturn:
    expect_edges(0);
    break;
  case ControlFlow::Invoke:
    if (!expect_edges(2))
      break;
    no_edge_to(is_exit, "the function's exit block");
    if (is_landing_pad(*b.outs[0]->dest) || !is_landing_pad(*b.outs[1]->dest))
      error("INVOKE needs a normal successor, then a landing pad");
    break;
  case ControlFlow::Jump:
  case ControlFlow::Conditional:
  case ControlFlow::ConditionalFixed:
  case ControlFlow::Indirect:
    if (shape == ControlFlow::Indirect) {
      if (!num_edges)
        error("the terminator requires at least one outgoing edge");
    } else if (!expect_edges(shape == ControlFlow::Jump ? 1 : 2)) {
      break;
    }
    no_edge_to(is_exit, "the function's exit block");
    no_edge_to(is_landing_pad, "a landing pad");
    break;
  }
  current_operation = nullptr;

  const BlockProperties &props = b.props;
  if (!props.has_probabilities)
    return;
  uint64_t sum = 0;
  for (uint32_t numerator : props.probabilities)
    sum += numerator;
  // Rounding permits one numerator of error per edge.
  uint64_t one = uint64_t(1) << 31;
  if (props.probabilities.size() != num_edges || num_edges < 2)
    error(str(props.probabilities.size()) + " successor probabilities for " + str(num_edges) + " outgoing edges");
  else if (sum + num_edges < one || sum > one + num_edges)
    error("successor probabilities do not sum to 1");
}

void Verifier::checkBlock(const Block &b, bool is_exit) {
  current_block = &b;
  for (unsigned i = 0, e = b.arguments.size(); i != e; ++i) {
    const Value &argument = *b.arguments[i];
    if (argument.owner != &b || argument.number != i)
      error("bad link or number of argument " + str(i));
    checkValueType(argument);
  }
  checkEdges(b);
  if (is_exit) {
    if (!b.operations.empty())
      error("the exit block must be empty");
    if (!b.outs.empty())
      error("the exit block must have no outgoing edges");
  } else if (b.operations.empty()) {
    error("a block should not be empty");
  } else {
    DenseSet<const Operation *> listed;
    for (Operation *op : b.operations) {
      if (!listed.insert(op).second)
        error(str(op->name->name) + " is listed twice");
      checkOperation(b, *op, op == b.operations.back());
    }
    if (problem.empty())
      checkControlFlow(b);
  }
  current_block = nullptr;
}

// Every use has to be dominated by its definition: across blocks by the
// dominator tree, within a block by the order once the function is scheduled.
// A use on an edge is at the end of the edge's source. The entry reaches every
// block, but for the exit of a function that never returns.
void Verifier::checkDominance() {
  DomTree dt(reversePostOrder(f));
  bool scheduled = f.hasProperty(FunctionProperty::Scheduled);
  DenseMap<const Operation *, unsigned> positions;
  auto is_invoke_result = [](const Value &v) {
    Operation *def = v.getDefiningOperation();
    return def && !v.type.isState() && def->name->shape == ControlFlow::Invoke;
  };
  auto check = [&](const Value *v, const Block &b, unsigned position) {
    if (!v)
      return;
    const Block *def_block = v->getBlock();
    if (is_invoke_result(*v) && def_block != &b && !dt.dominates(def_block->outs[0]->dest, &b))
      error("an invoke's results exist only on its normal edge");
    if (def_block != &b) {
      if (!dt.dominates(def_block, &b))
        error("defined in block bb" + str(def_block->number) + ", which does not dominate the use");
    } else if (Operation *def = v->getDefiningOperation();
               def && (scheduled || def->hasTrait(Trait::Terminator)) && positions.lookup(def) >= position) {
      error(str("used before ") + def->name->name + " defines it");
    }
  };
  for (Block *b : f.blocks) {
    if (!dt.getNode(b) && b != &f.getExit()) {
      problem = "the entry does not reach bb" + str(b->number);
      return;
    }
  }
  for (Block *b : f.blocks) {
    current_block = b;
    positions.clear();
    for (unsigned i = 0, e = b->operations.size(); i != e; ++i)
      positions[b->operations[i]] = i;
    for (unsigned i = 0, e = b->operations.size(); i != e; ++i) {
      current_operation = b->operations[i];
      for (Operand *o : current_operation->operands)
        check(o->get(), *b, i);
    }
    current_operation = nullptr;
    for (unsigned i = 0, e = b->outs.size(); i != e; ++i)
      for (Operand *o : b->outs[i]->operands) {
        const Value *v = o->get();
        check(v, *b, b->operations.size());
        if (i && v && is_invoke_result(*v) && v->getBlock() == b)
          error("an invoke's results exist only on its normal edge");
      }
  }
  current_block = nullptr;
}

// Values that are in registers at the same time have to be in registers that
// share no unit. Reads come before writes, so a result may take the register
// of an operand that dies there, but every result is a write, read or not. A
// clobber mask says what a value living across the operation loses, not what
// the results of the operation are in.
void Verifier::checkRegisterLifetimes() {
  Liveness live(f);
  // The live values with a register, and which one holds each unit.
  IdSet values(f.getNumValueIds());
  RegUnits occupied;
  const Value *owners[max_registers];
  auto units_of = [&](const Value &v) { return getUnits(v.type.assignedReg()); };
  auto occupy = [&](const Value &v, const char *when) {
    RegUnits units = units_of(v);
    if (occupied.intersects(units))
      forEachUnit(units & occupied, [&](unsigned unit) {
        error("two live values in $" + regName(owners[unit]->type.assignedReg()) + " and $" +
              regName(v.type.assignedReg()) + " " + when);
      });
    forEachUnit(units, [&](unsigned unit) { owners[unit] = &v; });
    occupied |= units;
  };
  auto add = [&](const Value *v, const char *when) {
    if (v && v->type.assignedReg() && values.insert(v))
      occupy(*v, when);
  };
  for (Block *b : f.blocks) {
    current_block = b;
    values.clear();
    occupied = RegUnits();
    for (const Value *v : live.getLiveOut(*b))
      add(v, "at the end of the block");
    for (Operation *op : reverse(b->operations)) {
      current_operation = op;
      for (const Value *r : op->results) {
        if (!r->type.assignedReg())
          continue;
        add(r, "behind the operation");
      }
      for (const Value *r : op->results)
        if (values.erase(r))
          occupied &= ~units_of(*r);
      if (op->hasTrait(Trait::Clobbers))
        forEachUnit(getClobberMask(*op) & occupied, [&](unsigned unit) {
          error("clobbers the live value in $" + regName(owners[unit]->type.assignedReg()));
        });
      if (op->hasTrait(Trait::ReadsAfterClobbers))
        for (const Operand *o : op->operands)
          if (const unsigned reg = o->get()->type.assignedReg();
              reg && o->c.kind == Constraint::RegClass && getClobberMask(*op).intersects(getUnits(reg)))
            error("clobbers its operand in $" + regName(reg));
      for (const Operand *o : op->operands)
        add(o->get(), "in front of the operation");
    }
    current_operation = nullptr;
  }
  current_block = nullptr;
}

std::string Verifier::run() {
  if (f.blocks.empty())
    return "function has no blocks";
  for (Block *b : f.blocks)
    if (!blocks_of_function.insert(b).second)
      return "bb" + str(b->number) + " is listed twice";
  for (Block *b : f.blocks) {
    checkBlock(*b, b == &f.getExit());
    if (!problem.empty())
      break;
  }
  // Only what is well formed has a dominator tree worth asking.
  if (problem.empty())
    checkDominance();
  if (problem.empty() && registers_assigned)
    checkRegisterLifetimes();
  return problem;
}

std::string verifyFunction(const MIFunction &f) { return Verifier(f).run(); }
} // namespace lamvil::mir
