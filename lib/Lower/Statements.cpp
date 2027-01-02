//===- Statements.cpp - Statements and scopes -----------------------------===//
#include "HIR/Operands.h"
#include "Lower/FunctionLowering.h"
#include "Lower/AsmConstraints.h"

using namespace lamvil;
using namespace lamvil::hir;
using Int = unsigned __int128;

//===----------------------------------------------------------------------===//
// Scopes
//===----------------------------------------------------------------------===//

// Runs the cleanups after the first `num_kept`, which stay for other ways out. `keeps_result`: not the
// destructor of the variable in the place of the result.
void FunctionLowering::leaveScopes(size_t num_kept, bool is_return, bool keeps_result) {
  const size_t outer_limit = unwind_limit;
  for (size_t i = cleanups.size(); i-- > num_kept && block != BlockId::None;) {
    const Cleanup c = cleanups[i];
    if ((!c.is_normal && !c.is_jumping) || (is_return && c.kind == Cleanup::RestoreStack) ||
        (keeps_result && c.kind == Cleanup::Destroy && c.variable && c.variable->is_result))
      continue;
    unwind_limit = std::min(outer_limit, i);
    runCleanup(c);
  }
  unwind_limit = outer_limit;
}

FunctionLowering::OuterBlock FunctionLowering::enterBlock(const Node &n) {
  const OuterBlock outer{scope, uint32_t(cleanups.size()), SourceLoc(n.d)};
  scope = uint32_t(n.a);
  for (NodeId s : body.list(n))
    statement(s);
  return outer;
}

void FunctionLowering::leaveBlock(OuterBlock outer) {
  const AtNode at(*this, outer.end_loc);
  popCleanups(outer.num_cleanups);
  scope = outer.scope;
}

void FunctionLowering::jump(Target t) {
  leaveScopes(t.num_cleanups);
  branch(t.label);
}

FunctionLowering::LabelId FunctionLowering::labelOf(const Label &label) {
  if (label.target == ~0u)
    label.target = uint32_t(newLabel());
  return LabelId(label.target);
}

uint32_t FunctionLowering::numKept(const Label &label) {
  if (auto it = label_cleanups.find(&label); it != label_cleanups.end())
    return it->second;
  // It comes later: what was declared in the scopes around it stays.
  auto is_around = [&](uint32_t outer) {
    uint32_t s = label.scope;
    while (body.scopes[s].depth > body.scopes[outer].depth)
      s = body.scopes[s].parent;
    return s == outer;
  };
  uint32_t num_kept = 0;
  size_t end = cleanups.size();
  for (const OpenExpression &e : open_expressions) {
    if (!is_around(e.scope)) {
      end = e.num_before_expression;
      break;
    }
    num_kept = e.num_cleanups;
  }
  while (num_kept != end && is_around(cleanups[num_kept].scope) && !cleanups[num_kept].is_jumping)
    ++num_kept;
  return num_kept;
}

void FunctionLowering::gotoLabel(const Label &label) { jump({labelOf(label), numKept(label)}); }

// The address of a label is a number.
void FunctionLowering::indirectGoto(const Node &n) {
  if (l.options.retpoline)
    return void(fail("computed goto with -mretpoline", l.void_type));
  std::vector<OpId> operands{scalar(n.a)};
  const LabelId none = newLabel();
  std::vector<LabelId> targets{none};
  // Labels outside of the scope of a variable array, which gives its memory back.
  std::vector<std::pair<LabelId, Target>> outer;
  for (const Label *label : body.taken_labels) {
    operands.push_back(f.getConst(Opcode::ConstInt, l.ptr, label->number)), targets.push_back(labelOf(*label));
    const uint32_t num_kept = numKept(*label);
    if (num_kept >= cleanups.size())
      continue;
    if (!std::all_of(cleanups.begin() + num_kept, cleanups.end(), [](const Cleanup &c) {
          return c.kind == Cleanup::RestoreStack || c.kind == Cleanup::EndLifetime;
        }))
      return l.fail("computed goto out of a scope with cleanups");
    outer.push_back({newLabel(), {targets.back(), num_kept}});
    targets.back() = outer.back().first;
  }
  append(Opcode::Switch, l.void_type, 0, operands);
  setSuccessors(targets);
  for (const auto &[label, target] : outer) {
    place(label);
    jump(target);
  }
  place(none);
  unreachable();
}

// The elements of a variable array of `size` bytes. `value`: a Fill for each of its bounds, or None.
void FunctionLowering::declareObjects(const Variable &v, OpId size, NodeId value) {
  const QualType element = elementOf(v.type);
  if (!sizeOf(element))
    return l.fail("variable array of a class of 0 bytes");
  const OpId count = arithmetic(Opcode::UDiv, size, longInteger(sizeOf(element)));
  const Address first{OpId(v.slot), 0};
  if (value != NodeId::None) {
    while (body[value].is(NodeKind::Fill))
      value = body[value].a;
    fillArray({first, element, alignOf(element)}, longInteger(0), count, value, NodeId::None);
  }
  if (!needsDestructor(element))
    return;
  Cleanup c{.kind = Cleanup::DestroyElements, .scope = scope};
  c.is_unwinding = true, c.type = element, c.address = first, c.value = newSlot(l.i64, 8);
  storeValue(count, c.value, 8);
  pushCleanup(std::move(c));
}

bool FunctionLowering::usesVariable(NodeId value, const Variable &v) const {
  const Node &n = body[value];
  bool result = n.is(NodeKind::DeclRef) && n.decl == &v;
  forEachOperand(body, n, [&](NodeId operand) { result = result || usesVariable(operand, v); });
  return result;
}

void FunctionLowering::declare(const Node &n) {
  const Variable &v = *as<Variable>(n.decl);
  if (!v.is_local) {
    // A function of a local class may use it when this body is gone.
    l.symbolOf(v);
    return;
  }
  // Constructors can stop in a debugger: the place of the variable is known before they run.
  if (!isVariable(v.type))
    recordVariable(v);
  if (isVariable(v.type)) {
    OpId size = scalar(n.b);
    Cleanup c{.kind = Cleanup::RestoreStack, .scope = scope};
    c.value = intrinsic(Intrinsic::StackSave, l.ptr, {}, true);
    pushCleanup(std::move(c));
    const uint32_t align = std::max({16u, alignOf(v.type), v.attrs.align});
    v.slot = uint32_t(append(Opcode::Alloca, l.ptr, std::countr_zero(align), {size}, uint32_t(l.i8)));
    recordVariable(v);
    if (isFilled(v))
      setMemory(OpId(v.slot), integer(l.i8, *l.options.initial_byte), size, 16);
    if (l.options.is_cxx && elementOf(v.type)->isRecord())
      declareObjects(v, size, n.a);
    else if (n.a != NodeId::None)
      setMemory(OpId(v.slot), integer(l.i8, 0), size, 16);
  } else if (n.a != NodeId::None) {
    // No jump passes an initialization in C++.
    if (!v.is_result && (isInMemory(v.type) || v.type->isArray()) && (l.options.is_cxx || !isBypassed(v)))
      beginLifetime(slotOf(v));
    // A constructor can leave members as they are. A scalar is only read before it has its value in `int x = x;`.
    if (isFilled(v) && (isInMemory(v.type) || v.type->isArray() || usesVariable(n.a, v)))
      setMemory(slotOf(v), integer(l.i8, *l.options.initial_byte), longInteger(sizeOf(v.type)), alignOfSlot(v));
    Place p{{slotOf(v), 0}, v.type, alignOfSlot(v), v.type.isVolatile()};
    p.is_whole_object = !v.is_result || result_info.kind != PassInfo::Memory;
    initialize(p, n.a);
  } else {
    if (!v.is_result && (isInMemory(v.type) || v.type->isArray()) && !isBypassed(v))
      beginLifetime(slotOf(v));
    if (isFilled(v))
      setMemory(slotOf(v), integer(l.i8, *l.options.initial_byte), longInteger(sizeOf(v.type)), alignOfSlot(v));
  }
  requireBlock();
  if (l.options.is_cxx && !isVariable(v.type) && needsDestructor(v.type))
    pushDestroy(v.type, {slotOf(v), 0}, true, &v);
  if (v.attrs.rare->cleanup) {
    Cleanup c{.kind = Cleanup::CallFunction, .scope = scope};
    c.is_unwinding = true, c.variable = &v;
    pushCleanup(std::move(c));
  }
}

//===----------------------------------------------------------------------===//
// Loops and branches
//===----------------------------------------------------------------------===//

// Whether a loop with this condition may be taken to end if it has no effect. Not if the condition can be a constant:
// it is one without variables that change.
bool FunctionLowering::isFinite(NodeId condition) const {
  if (!l.options.opt_level || !l.options.finite_loops || condition == NodeId::None)
    return false;
  bool is_open = false;
  auto visit = [&](auto &self, NodeId id) -> void {
    const Node &n = body[id];
    if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Variable)
      is_open |= !as<Variable>(*n.decl).is_constexpr && !n.type.isConst();
    else if (n.is(NodeKind::Deref) && !n.type.isConst())
      is_open = true;
    else if (!is_open)
      forEachOperand(body, n, [&](NodeId operand) { self(self, operand); });
  };
  visit(visit, condition);
  ConstantValue v;
  return is_open && !Evaluator(body).evaluate(condition, v);
}

// A loop without a body needs no block for it, which the optimizer keeps if its branch is marked.
bool FunctionLowering::isEmpty(NodeId statement) const {
  const Node &n = body[statement];
  return n.is(NodeKind::Null) ||
         (n.is(NodeKind::Block) && std::ranges::all_of(body.list(n), [&](NodeId s) { return isEmpty(s); }));
}

// While and Do.
void FunctionLowering::loop(const Node &n) {
  const LabelId start = newLabel(), next = newLabel(), end = newLabel();
  const Target outer_break = std::exchange(break_target, {end, uint32_t(cleanups.size())});
  const Target outer_continue = std::exchange(continue_target, {next, uint32_t(cleanups.size())});
  if (n.is(NodeKind::While)) {
    place(next, true);
    labels[next].is_finite_loop = isFinite(n.a);
    branchOn(n.a, isEmpty(n.b) ? next : start, end);
    place(start);
    if (block != BlockId::None || body[n.b].flags & Node::HasLabel)
      statement(n.b);
    branch(next);
  } else {
    place(start, true);
    labels[start].is_finite_loop = isFinite(n.b);
    statement(n.a);
    place(next);
    if (block != BlockId::None)
      branchOn(n.b, start, end);
  }
  place(end);
  break_target = outer_break, continue_target = outer_continue;
}

void FunctionLowering::loopBody(const Node &n) {
  const LabelId next = newLabel();
  const Target outer_continue = std::exchange(continue_target, {next, uint32_t(cleanups.size())});
  statement(n.a);
  place(next);
  if (block != BlockId::None)
    statement(n.b);
  continue_target = outer_continue;
}

void FunctionLowering::forLoop(NodeId id) {
  const Node &n = body[id];
  const OuterBlock outer{scope, uint32_t(cleanups.size()), 0};
  scope = uint32_t(body[NodeId(uint32_t(id) + 1)].a);
  // Several declarations are a block, but live as long as the loop.
  if (n.a != NodeId::None && body[n.a].is(NodeKind::Block))
    enterBlock(body[n.a]);
  else if (n.a != NodeId::None)
    statement(n.a);
  const LabelId head = newLabel(), start = newLabel(), next = newLabel(), end = newLabel();
  const Target outer_break = std::exchange(break_target, {end, uint32_t(cleanups.size())});
  const Target outer_continue = std::exchange(continue_target, {next, uint32_t(cleanups.size())});
  place(head, true);
  labels[head].is_finite_loop = isFinite(n.b);
  if (n.b != NodeId::None) {
    branchOn(n.b, n.c == NodeId::None && isEmpty(n.d) ? head : start, end);
    place(start);
  }
  if (block != BlockId::None || body[n.d].flags & Node::HasLabel)
    statement(n.d);
  place(next);
  if (block != BlockId::None && n.c != NodeId::None)
    statement(n.c);
  branch(head);
  place(end);
  break_target = outer_break, continue_target = outer_continue;
  leaveBlock(outer);
}

void FunctionLowering::switchOn(const Node &n) {
  const LabelId end = newLabel();
  LabelId other = end;
  SwitchState state;
  std::vector<uint64_t> values;
  std::vector<LabelId> targets{LabelId::None};
  struct Range {
    Int low, distance;
    LabelId label;
  };
  std::vector<Range> ranges;
  OpId v = block == BlockId::None ? OpId::None : scalar(n.a);
  requireBlock();
  const QualType type = body[n.a].type;
  NodeId last = NodeId::None;
  for (NodeId c = n.c; c != NodeId::None; last = c, c = body[c].d) {
    const Node &node = body[c];
    // "case 1: case 2:" is one place.
    const LabelId label = last != NodeId::None && body[last].a == c ? state.labels.back() : newLabel();
    state.cases.push_back(c), state.labels.push_back(label);
    if (node.b == NodeId::None) {
      other = label;
      continue;
    }
    const Int low = body[node.b].int_value, high = node.c == NodeId::None ? low : body[node.c].int_value;
    if (isSigned(type) ? __int128(low) > __int128(high) : low > high)
      continue;
    if (high - low >= 64 || widthOf(type) > 64) {
      ranges.push_back({low, high - low, label});
      continue;
    }
    for (Int x = low;; ++x) {
      values.push_back(uint64_t(x)), targets.push_back(label);
      if (x == high)
        break;
    }
  }
  targets[0] = other;
  std::vector<uint64_t> sorted = values;
  std::sort(sorted.begin(), sorted.end());
  if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end())
    l.fail("duplicate case value");
  if (v == OpId::None)
    unreachable();
  for (const Range &r : ranges)
    if (block != BlockId::None) {
      OpId distance = arithmetic(Opcode::Sub, v, constant(r.low, type));
      const LabelId next = newLabel();
      branch(compare(5, distance, constant(r.distance, type)), r.label, next);
      place(next);
    }
  if (block != BlockId::None) {
    if (f[v].opc == Opcode::ConstInt) {
      const uint64_t mask = ~0ull >> (64 - std::min(64u, registerWidthOf(type)));
      size_t i = 0;
      while (i != values.size() && (values[i] & mask) != f.constBits(v))
        ++i;
      branch(i == values.size() ? other : targets[i + 1]);
    } else if (values.empty()) {
      branch(other);
    } else {
      std::vector<OpId> operands{v};
      for (uint64_t x : values)
        operands.push_back(integer(f[v].type, x));
      append(Opcode::Switch, l.void_type, 0, operands);
      setSuccessors(targets);
    }
  }
  const Target outer_break = std::exchange(break_target, {end, uint32_t(cleanups.size())});
  switches.push_back(std::move(state));
  statement(n.b);
  switches.pop_back();
  break_target = outer_break;
  place(end);
}

// Stores the result to its place, or returns it if it is one value.
OpId FunctionLowering::evaluateResult(NodeId n) {
  if (result_info.kind == PassInfo::Ignore && !needsDestructor(result_type)) {
    discard(n);
  } else if (result_info.kind == PassInfo::Direct) {
    const ComplexValue v = value(n);
    if (result_type->isComplex()) {
      const TypeId type = result_info.parts[0];
      OpId x = append(Opcode::InsertElement, type, 0, {poison(type), v.real, longInteger(0)});
      return append(Opcode::InsertElement, type, 0, {x, v.imaginary, longInteger(1)});
    }
    return result_type->isVector() ? loadValue(result_info.parts[0], v.real, alignOf(result_type)) : v.real;
  } else {
    initialize(resultPlace(), n);
  }
  requireBlock();
  return OpId::None;
}

// `result`: from evaluateResult(). `keeps_result`: a variable is in the place of the result.
void FunctionLowering::leaveFunction(OpId result, bool keeps_result) {
  leaveScopes(0, true, keeps_result);
  if (result_info.kind == PassInfo::Direct)
    returned.push({OpId::None, block, result});
  if (return_label == LabelId::None)
    return_label = newLabel();
  branch(return_label);
}

// The attribute musttail: nothing comes between the call and the return.
void FunctionLowering::returnCall(const Node &call) {
  const bool has_cleanup = std::ranges::any_of(cleanups, [](const Cleanup &c) {
    return (c.is_normal || c.is_jumping) && c.kind != Cleanup::RestoreStack && c.kind != Cleanup::EndLifetime;
  });
  if (has_cleanup || result_adjustment) {
    l.fail("'musttail' in this function");
    return unreachable();
  }
  const bool in_memory = result_info.kind == PassInfo::Memory;
  const Place result = in_memory ? resultPlace() : Place();
  const OpId v = this->call(call, in_memory ? &result : nullptr, /*must_tail=*/true);
  if (f[v].opc != Opcode::Call)
    l.fail("'musttail' for this function");
  if (info.result == l.void_type)
    append(Opcode::Ret, l.void_type, 0, {});
  else
    append(Opcode::Ret, l.void_type, 0, {v});
  block = BlockId::None;
  is_dead_block = false;
}

void FunctionLowering::returnValue(const Node &n) {
  ++num_returns;
  return_loc = loc;
  if (n.extra & ReturnTailCall)
    return returnCall(body[n.a]);
  OpId result = OpId::None;
  if (!n.extra && n.a != NodeId::None)
    result = evaluateResult(n.a);
  else if (result_info.kind == PassInfo::Direct)
    result = poison(result_info.parts[0]);
  leaveFunction(result, n.extra);
}

// Names of operands become their numbers, and %l1 and %l[name] of asm goto the number of a local label. On x86, only
// the first of {AT&T|Intel} is left. False: there is no such name.
static bool expandAsmText(const AsmStatement &s, bool has_variants, std::string &text) {
  bool is_in_braces = false, is_skipped = false;
  for (size_t i = 0; i != s.text.size(); ++i) {
    const char c = s.text[i];
    // The assembler also knows `|`: .long 1 | 2
    if (has_variants && (c == '{' || (is_in_braces && (c == '|' || c == '}')))) {
      is_in_braces = c != '}', is_skipped = c == '|';
      continue;
    }
    if (is_skipped) {
      i += c == '%';
      continue;
    }
    text += c;
    if (c != '%' || i + 1 == s.text.size())
      continue;
    if (s.text[i + 1] == 'l' && !s.labels.empty() && i + 2 != s.text.size()) {
      const bool has_name = s.text[i + 2] == '[';
      const size_t start = i + 2 + has_name;
      const size_t end =
          std::min(has_name ? s.text.find(']', start) : s.text.find_first_not_of("0123456789", start), s.text.size());
      const std::string_view name = s.text.substr(start, end - start);
      const int label = has_name ? s.labelNamed(name) : s.labelNumbered(atoi(std::string(name).c_str()));
      if (label < 0 || name.empty() || (has_name && end == s.text.size()))
        return false;
      text.pop_back();
      text += std::to_string(InlineAsm::first_label + 1 + label) + "f";
      i = end - !has_name;
      continue;
    }
    text += s.text[++i];
    if (isalpha(uint8_t(s.text[i])) && i + 1 < s.text.size() && s.text[i + 1] == '[')
      ++i;
    else if (s.text[i] == '[')
      text.pop_back();
    else
      continue;
    const size_t end = s.text.find(']', i);
    const int number = end == s.text.npos ? -1 : s.operandNamed(s.text.substr(i + 1, end - i - 1));
    if (number < 0)
      return false;
    text += std::to_string(number);
    i = end;
  }
  return true;
}

// Returns the block of InlineAsm for `num_operands` operands.
OpId FunctionLowering::newAsmBlock(size_t num_operands) {
  const OpId block = newSlot(m.getBytesType(16 * num_operands), asmAlign());
  if (l.lifetime_start != ~0u && f[block].opc == Opcode::Alloca)
    markLifetime(block, l.lifetime_start);
  return block;
}

// Behind the last use of the block, so that all blocks of a function can share their place.
void FunctionLowering::endAsmBlock(OpId block) {
  if (l.lifetime_end != ~0u && f[block].opc == Opcode::Alloca)
    markLifetime(block, l.lifetime_end);
}

// Returns the type of a value of `size` bytes in the register of `o`, or void if none has the size.
TypeId FunctionLowering::typeInRegister(const InlineAsm::Operand &o, uint32_t size) {
  using Operand = InlineAsm::Operand;
  if (o.kind == Operand::Memory)
    return l.ptr;
  if (o.kind == Operand::Vector || (o.kind == Operand::Fixed && o.name.starts_with("xmm")))
    return size == 4 ? l.f32 : size == 8 ? l.f64 : size == 16 ? l.vectorType(l.i8, 16) : l.void_type;
  return size == 1 || size == 2 || size == 4 || size == 8 ? l.integerType(8 * size) : l.void_type;
}

// Runs `a`, whose operands are in `args[0]`, a block. Values in registers become arguments and results, so that the
// passes can remove the block.
void FunctionLowering::callAssembly(InlineAsm a, std::vector<OpId> args, const AsmEffects &effects) {
  using Operand = InlineAsm::Operand;
  // The code generators have two registers for the parts of a value.
  constexpr uint32_t max_results = 2;
  const OpId block = args[0];
  TypeId types[max_results];
  size_t written[max_results];
  uint32_t num_results = 0;
  bool is_block_used = false, has_address_in_block = false;
  auto slot = [&](size_t i) { return materialize({block, int64_t(16 * i)}); };
  for (size_t i = 0; i != a.operands.size(); ++i) {
    Operand &o = a.operands[i];
    if (o.kind == Operand::Immediate || o.kind == Operand::Constant || o.kind == Operand::Tied ||
        o.kind == Operand::StackPointer)
      continue;
    const bool is_flag = o.kind == Operand::Flag, is_memory = o.kind == Operand::Memory;
    const bool is_written = is_flag || (o.is_written && !is_memory);
    const TypeId type = typeInRegister(o, a.registerSize(i)), written_type = typeInRegister(o, is_flag ? 1 : o.size);
    if (m.target.isAArch64() || type == l.void_type || written_type == l.void_type ||
        (is_written && num_results == max_results)) {
      is_block_used = true, has_address_in_block |= is_memory;
      continue;
    }
    if (is_memory || (o.is_read && !is_flag)) {
      OpId v = loadValue(type, slot(i), asmAlign());
      if (type == l.i8 || type == l.i16)
        v = append(Opcode::ZExt, l.i32, 0, {v});
      o.argument = args.size();
      args.push_back(v);
    }
    if (is_written)
      types[num_results] = written_type, written[num_results] = i, o.result = ++num_results;
  }
  if (!is_block_used)
    args[0] = f.getConst(Opcode::ConstNull, l.ptr, 0);
  const TypeId type = !num_results ? l.void_type : num_results == 1 ? types[0] : l.pairType(types[0], types[1]);
  CallInfo info;
  info.kind = Intrinsic::InlineAsm, info.assembly = m.assembly.size();
  info.is_intrinsic = true;
  info.reads = effects.clobbers_memory || effects.reads || is_block_used;
  info.writes = effects.clobbers_memory || effects.writes || is_block_used;
  info.arg_mem_only = !effects.clobbers_memory && !has_address_in_block && (info.reads || info.writes);
  // Equal calls that are not volatile can be merged, and deleted if nothing uses the results.
  info.writes_hidden = effects.is_volatile;
  info.may_free = effects.clobbers_memory;
  info.may_not_return = info.may_unwind = false;
  args.push_back(poison(l.ptr));
  const OpId call = append(Opcode::Call, type, 0, args, l.callId(info));
  for (uint32_t i = 0; i != num_results; ++i) {
    OpId v = num_results == 1 ? call : extract(call, i, types[i]);
    // The instruction writes only the lowest byte.
    if (const Operand &o = a.operands[written[i]]; o.kind == Operand::Flag && o.size != 1)
      v = append(Opcode::ZExt, l.integerType(8 * o.size), 0, {v});
    storeValue(v, slot(written[i]), asmAlign());
  }
  m.assembly.push_back(std::move(a));
}

// Runs an instruction whose only operand is the memory at `address`, written %0 in `text`.
void FunctionLowering::assembly(std::string_view text, OpId address, uint32_t size, std::vector<std::string> clobbers) {
  InlineAsm a;
  a.text = text, a.has_operands = true;
  a.operands.push_back({.kind = InlineAsm::Operand::Memory, .size = size});
  a.clobbers = std::move(clobbers);
  const OpId block = newAsmBlock(1);
  storeValue(address, block, 8);
  callAssembly(std::move(a), {block}, {});
  endAsmBlock(block);
}

// Runs `text`, which reads `inputs` and writes `outputs`, and then returns the values of the outputs. The first input
// is in the register of the first output if that is_read.
SmallVector<OpId> FunctionLowering::assembly(std::string_view text, std::vector<InlineAsm::Operand> operands,
                                             std::span<const OpId> inputs, std::span<const TypeId> outputs) {
  InlineAsm a;
  a.text = text, a.has_operands = true;
  const OpId block = newAsmBlock(operands.size());
  auto slot = [&](size_t i) { return materialize({block, int64_t(16 * i)}); };
  size_t num_inputs = 0;
  for (size_t i = 0; i != operands.size(); ++i)
    if (operands[i].is_read)
      storeValue(inputs[num_inputs++], slot(i), asmAlign());
  a.operands = std::move(operands);
  callAssembly(std::move(a), {block}, {});
  SmallVector<OpId> results;
  for (size_t i = 0; i != outputs.size(); ++i)
    results.push_back(loadValue(outputs[i], slot(i), asmAlign()));
  endAsmBlock(block);
  return results;
}

void FunctionLowering::assembly(const AsmStatement &s) {
  using Operand = InlineAsm::Operand;
  struct Output {
    Place to, from;
  };
  InlineAsm a;
  std::vector<Output> outputs;
  static constexpr std::string_view no_registers[] = {"cc", "memory", "flags", "fpsr", "dirflag"};
  for (std::string_view c : s.clobbers)
    if (c.remove_prefix(c.starts_with('%')); std::ranges::find(no_registers, c) == std::end(no_registers))
      a.clobbers.emplace_back(c);
  // One without a text can still ask for registers to be saved: a garbage collector then finds those of the callers.
  const bool has_text = s.text.find_first_not_of(" \t\n") != s.text.npos, is_empty = !has_text && a.clobbers.empty();
  auto refuse = [&](std::string_view what) { l.fail("inline asm: " + std::string(what)); };
  // GCC documents that basic asm may access any memory.
  AsmEffects effects{.is_volatile = s.is_volatile, .clobbers_memory = s.is_basic || is_contained(s.clobbers, "memory")};
  const bool is_aarch64 = m.target.isAArch64();
  const auto asmOperand = is_aarch64 ? asmOperandOfAArch64 : asmOperandOfX86;
  // Of `register long x asm("r10")`.
  auto register_variable = [&](NodeId e) -> const Variable * {
    const Node &n = body[body[e].is(NodeKind::Load) ? body[e].a : e];
    if (!n.is(NodeKind::DeclRef) || n.decl->kind != DeclKind::Variable)
      return nullptr;
    const Variable &v = *as<Variable>(n.decl);
    return v.storage == Storage::Register && v.is_local && !v.attrs.rare->asm_name.empty() ? &v : nullptr;
  };
  auto register_of = [&](NodeId e) {
    const Variable *const v = register_variable(e);
    const std::string_view name = v ? v->attrs.rare->asm_name : std::string_view();
    return name.substr(name.starts_with('%'));
  };
  const bool may_jump = !s.labels.empty() && has_text;
  const OpId block = newAsmBlock(s.outputs.size() + s.inputs.size() + may_jump);
  std::vector<OpId> args{block};
  auto place_of = [&](size_t i, QualType type) { return Place{{block, int64_t(16 * i)}, type, asmAlign()}; };
  auto add = [&](Operand o, QualType type) {
    o.size = sizeOf(type);
    a.operands.push_back(std::move(o));
    return place_of(a.operands.size() - 1, type);
  };
  // Sets the slot of an operand in a register.
  auto set = [&](const Place &slot, NodeId value) {
    if (slot.type->isRecord())
      initialize(slot, value);
    else
      store(slot, scalar(value));
  };
  auto copy = [&](const Place &to, const Place &from) {
    if (to.type->isRecord())
      copyObject(to, from);
    else
      store(to, load(from));
  };
  auto add_memory = [&](const Place &p) {
    const Place pointer = add({.kind = Operand::Memory}, p.type.unqualified());
    storeValue(materialize(p.address), materialize(pointer.address), 8);
  };

  for (const AsmOperand &o : s.outputs) {
    // "+r" (sp) says that the text calls a function.
    if (isStackPointer(body[o.value])) {
      if (o.constraint != "+r" && o.constraint != "=r")
        return refuse("constraint '" + std::string(o.constraint) + "'");
      add({.kind = Operand::StackPointer}, body[o.value].type.unqualified());
      effects.is_volatile = true;
      continue;
    }
    const Place to = lvalue(o.value);
    const QualType type = to.type.unqualified();
    const bool is_flag = o.constraint.starts_with("=@cc");
    std::optional<Operand> kind = is_flag ? Operand{.kind = Operand::Flag, .name = std::string(o.constraint.substr(4))}
                                          : asmOperand(o.constraint, type, {}, register_of(o.value));
    if (!kind || (kind->kind == Operand::Memory ? to.bit_field != nullptr : to.isAtomic()))
      return refuse("constraint '" + std::string(o.constraint) + "'");
    if (kind->kind == Operand::Memory) {
      add_memory(to);
      effects.writes = true, effects.reads |= o.constraint.starts_with('+');
      continue;
    }
    kind->is_written = true;
    kind->is_read = o.constraint.starts_with('+');
    const Place slot = add(*kind, type);
    if (kind->is_read)
      copy(slot, to);
    // The instruction writes the lowest byte.
    if (is_flag)
      store(slot, constant(0, type));
    outputs.push_back({to, slot});
  }
  for (const AsmOperand &i : s.inputs) {
    const Node &n = body[i.value];
    const QualType type = n.type.unqualified();
    const std::string_view c = i.constraint.substr(std::min(i.constraint.find_first_not_of("%&"), i.constraint.size()));
    int tied = c.starts_with('[')                         ? s.operandNamed(c.substr(1, c.find(']') - 1))
               : !c.empty() && c[0] >= '0' && c[0] <= '9' ? atoi(std::string(c).c_str())
                                                          : -1;
    std::optional<Operand> kind;
    if (tied < 0)
      kind = asmOperand(c, type, n.is(NodeKind::IntConst) ? std::optional(int64_t(n.int_value)) : std::nullopt,
                        register_of(i.value));
    // One register for an output and an input is a tie, too. An output that is read has to have the value of the input:
    // asm("..." : "+r"(r11) : "r"(r11))
    for (size_t j = 0; j != s.outputs.size() && kind && kind->kind == Operand::Fixed; ++j)
      if (a.operands[j].kind == Operand::Fixed && a.operands[j].name == kind->name &&
          (!a.operands[j].is_read ||
           (register_variable(i.value) && register_variable(i.value) == register_variable(s.outputs[j].value))))
        tied = j, kind.reset();
    if (tied >= 0) {
      const bool is_known = size_t(tied) < s.outputs.size() && a.operands[tied].kind < Operand::Memory;
      if (!is_known || (type->isAggregate() && !fitsGeneralRegister(type)) || type->isComplex() ||
          sizeOf(type) > std::max<uint64_t>(8, a.operands[tied].size))
        return refuse("constraint '" + std::string(c) + "'");
      a.operands[tied].is_read = true;
      const Place slot = place_of(tied, type);
      // The instruction reads as much as the output has.
      if (sizeOf(type) < a.operands[tied].size)
        storeValue(integer(l.i64, 0), materialize(slot.address), 8);
      set(slot, i.value);
      a.operands.push_back({.kind = Operand::Tied, .size = uint32_t(sizeOf(type)), .value = tied});
      continue;
    }
    if (!kind)
      return refuse("constraint '" + std::string(c) + "'");
    if (kind->kind == Operand::Immediate) {
      a.operands.push_back(*kind);
      continue;
    }
    // static inline __attribute__((always_inline)) void f(int i) { asm("# %0" : : "i"(i)); }
    if (kind->kind == Operand::Constant) {
      a.operands.push_back(
          {.kind = Operand::Constant, .size = uint32_t(sizeOf(type)), .argument = uint32_t(args.size())});
      args.push_back(scalar(i.value));
      continue;
    }
    kind->is_read = true;
    effects.reads |= kind->kind == Operand::Memory;
    if (kind->kind == Operand::Memory && (n.isLValue() || n.is(NodeKind::Load))) {
      add_memory(lvalue(n.isLValue() ? i.value : n.a));
    } else if (kind->kind == Operand::Memory) {
      const Place p{{newSlot(type), 0}, type, alignOf(type)};
      initialize(p, i.value);
      add_memory(p);
    } else {
      set(add(*kind, type), i.value);
    }
  }

  // An operand with a + has a second number, behind the inputs: "addl %1, %0" : "+r"(i)
  for (uint32_t i = 0; i != s.outputs.size(); ++i)
    if (s.outputs[i].constraint.starts_with('+'))
      a.operands.push_back({.kind = Operand::Tied, .size = a.operands[i].size, .value = i});
  a.has_operands = !s.is_basic;
  if (!has_text)
    a.text = is_empty ? "" : "\n";
  else if (s.is_basic)
    a.text = s.text;
  else if (!expandAsmText(s, !is_aarch64, a.text))
    return refuse("name of an operand");
  const uint32_t target = a.operands.size();
  if (may_jump) {
    // The number of the label that the text jumped to, or 0:
    //   text; mov $0, %k2; jmp 900000f; 900001: mov $1, %k2; jmp 900000f; 900002: mov $2, %k2; 900000:
    const std::string number = std::to_string(target), end = std::to_string(InlineAsm::first_label);
    a.num_labels = s.labels.size(), a.labels_at = a.text.size();
    a.operands.push_back({.kind = Operand::General, .is_written = true, .size = 4});
    for (size_t i = 0; i <= s.labels.size(); ++i) {
      if (i)
        a.text += (is_aarch64 ? "\n\tb " : "\n\tjmp ") + end + "f\n" + std::to_string(InlineAsm::first_label + i) + ":";
      a.text += is_aarch64 ? "\n\tmov %w" + number + ", #" + std::to_string(i)
                           : "\n\tmovl $" + std::to_string(i) + ", %k" + number;
    }
    a.text += "\n" + end + ":\n";
  }
  callAssembly(std::move(a), std::move(args), effects);
  for (const Output &o : outputs)
    copy(o.to, o.from);
  if (!may_jump)
    return endAsmBlock(block);
  std::vector<OpId> operands{loadValue(l.i32, materialize({block, int64_t(16 * target)}), asmAlign())};
  endAsmBlock(block);
  const LabelId next = newLabel();
  std::vector<LabelId> targets{next};
  for (size_t i = 0; i != s.labels.size(); ++i)
    operands.push_back(integer(l.i32, i + 1)), targets.push_back(newLabel());
  // The text usually runs to its end, above all the nop of a static branch in Linux.
  if (s.labels.size() == 1) {
    branch(append(Opcode::ICmp, l.i1, predFlags(Pred::EQ), {operands[0], operands[1]}), targets[1], next,
           Likelihood::Unlikely);
  } else {
    append(Opcode::Switch, l.void_type, 0, operands);
    setSuccessors(targets);
  }
  for (size_t i = 0; i != s.labels.size(); ++i) {
    place(targets[i + 1]);
    gotoLabel(*s.labels[i]);
  }
  place(next);
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

void FunctionLowering::statement(NodeId id) {
  const AtNode at(*this, 0);
  for (;;) {
    const Node &n = body[id];
    moveTo(n.loc);
    // Nothing gets here, except to a label inside.
    if (block == BlockId::None && !(n.flags & Node::HasLabel) && !n.is(NodeKind::Block))
      return;
    if (isExpression(n.kind)) {
      const size_t count = cleanups.size();
      discard(id);
      popCleanups(count);
      return leaveDeadBlock();
    }
    switch (n.kind) {
    case NodeKind::Block:
      return leaveBlock(enterBlock(n));
    case NodeKind::If: {
      const LabelId if_true = newLabel(), if_false = newLabel(), end = newLabel();
      if (block != BlockId::None)
        branchOn(n.a, if_true, if_false, Likelihood(n.extra));
      place(if_true);
      statement(n.b);
      if (n.c != NodeId::None) {
        branch(end);
        place(if_false);
        statement(n.c);
        place(end);
      } else {
        place(if_false);
      }
      return;
    }
    case NodeKind::While:
    case NodeKind::Do:
      return loop(n);
    case NodeKind::For:
      return forLoop(id);
    case NodeKind::LoopBody:
      return loopBody(n);
    case NodeKind::Switch:
      return switchOn(n);
    case NodeKind::Case: {
      SwitchState &s = switches.back();
      while (s.cases[s.next] != id)
        ++s.next;
      const LabelId label = s.labels[s.next];
      if (s.next + 1 == s.labels.size() || s.labels[s.next + 1] != label)
        place(label);
      id = n.a;
      continue;
    }
    case NodeKind::LabelStatement: {
      const Label &label = *as<Label>(n.decl);
      label_cleanups[&label] = cleanups.size();
      place(labelOf(label), true);
      id = n.a;
      continue;
    }
    case NodeKind::Goto:
      return gotoLabel(*as<Label>(n.decl));
    case NodeKind::IndirectGoto:
      return indirectGoto(n);
    case NodeKind::Break:
      return jump(break_target);
    case NodeKind::Continue:
      return jump(continue_target);
    case NodeKind::Return:
      return returnValue(n);
    case NodeKind::CoReturn:
      if (n.a != NodeId::None)
        discard(n.a);
      return jump(body_end);
    case NodeKind::Declare:
      declare(n);
      return leaveDeadBlock();
    case NodeKind::Asm:
      return assembly(body.assembly[uint32_t(n.a)]);
    case NodeKind::Unreachable:
      return unreachable();
    case NodeKind::Initialize:
      return initializePart(n);
    case NodeKind::SetVPtrs:
      return setTablePointers();
    case NodeKind::DestroyLater:
      return destroyPartLater(n);
    case NodeKind::Try:
      return tryBlock(id);
    case NodeKind::GuardedInit:
      return guardedInit(n);
    default:
      return;
    }
  }
}
