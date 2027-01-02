//===- Warnings.cpp - What is suspicious in a function --------------------===//
#include "Warn/Warnings.h"
#include "HIR/Builtins.h"
#include "HIR/Evaluate.h"
#include "HIR/Operands.h"
#include "Support/DenseMap.h"

namespace lamvil::hir {
namespace {
class Walker {
  const Function &f;
  const Body &body;
  const WarningOptions &options;
  std::vector<Warning> &out;

  // Control reaches the place of the walk.
  bool is_live = true;
  // Something ends the function: a return, or a call that does not come back.
  bool has_exit = false;

  struct Target {
    bool is_break_reached = false, is_continue_reached = false;
  };
  std::vector<Target> breaks, continues;
  struct Switch {
    bool is_live;
    // The Case that a constant condition leads to, or None.
    NodeId taken = NodeId::None;
    bool is_after_label = false;
  };
  std::vector<Switch> switches;

  // A local variable without initializer. Order in the source stands for order of execution, except in loops.
  struct State {
    // The number of loops that began before it was declared.
    uint32_t num_loops;
    bool is_written = false;
    // The first read before any write.
    SourceLoc read = 0;
    // The number of loops around the read.
    uint32_t depth_of_read = 0;
  };
  DenseMap<const Decl *, State> variables;
  // The loops around the place, by the order of their beginning.
  std::vector<uint32_t> loops;
  uint32_t num_loops = 0;
  bool has_labels = false;
  // The label that the step of the loop around jumps to, as long as no other jump to it is reachable.
  const Decl *step_label = nullptr;

  void read(const Node &n);
  void write(const Decl *d);
  void object(NodeId id, bool is_read);
  void expression(NodeId id);
  void operand(NodeId id) {
    if (id != NodeId::None)
      expression(id);
  }
  // Control does not come back.
  void end() { has_exit |= std::exchange(is_live, false); }
  // An object is destroyed before control leaves its scope.
  void create(QualType type) {
    if (type->isRecord() && type->record->destructor && type->record->destructor->attrs.is_noreturn)
      end();
  }
  std::optional<bool> condition(NodeId id);
  std::optional<bool> logical(const Node &n);
  const Decl *jumpOf(NodeId step) const;
  void loop(NodeId condition, NodeId step, NodeId inner, bool is_do);
  void switchOn(const Node &n);
  bool coversEnumeration(const Node &n) const;
  // A default is in the list, too. None if no Case has the value.
  NodeId caseOf(const Node &n, __int128 value) const;
  void statement(NodeId id);

public:
  Walker(const Function &f, const Body &body, const WarningOptions &options, std::vector<Warning> &out)
      : f(f), body(body), options(options), out(out) {}
  void run();
};
} // namespace

void Walker::read(const Node &n) {
  auto it = variables.find(n.decl);
  if (it == variables.end() || it->second.is_written || it->second.read || !is_live)
    return;
  it->second.read = n.loc;
  it->second.depth_of_read = loops.empty() ? 0 : loops.back();
}

void Walker::write(const Decl *d) {
  auto it = variables.find(d);
  if (it == variables.end())
    return;
  State &s = it->second;
  s.is_written = true;
  // In a loop that the read is in, too, the write can come first.
  for (uint32_t loop : loops)
    if (loop > s.num_loops && loop <= s.depth_of_read)
      s.read = 0;
}

// `is_read`: its value is needed. Otherwise it is written, or anything can happen.
void Walker::object(NodeId id, bool is_read) {
  const Node &n = body[id];
  if (!n.is(NodeKind::DeclRef))
    return expression(id);
  is_read ? read(n) : write(n.decl);
}

void Walker::expression(NodeId id) {
  const Node &n = body[id];
  switch (n.kind) {
  case NodeKind::IntConst:
  case NodeKind::FloatConst:
  case NodeKind::String:
  case NodeKind::Opaque:
  case NodeKind::LabelAddress:
    return;
  case NodeKind::DeclRef:
    return write(n.decl);
  case NodeKind::Load:
    return object(n.a, !n.type->isAggregate() && !n.type->isNullPtr());
  case NodeKind::Assign:
    expression(n.b);
    return object(n.a, false);
  case NodeKind::Update:
    operand(n.b);
    object(n.a, true);
    return object(n.a, false);
  case NodeKind::LogicalAnd:
  case NodeKind::LogicalOr:
    logical(n);
    return;
  case NodeKind::Conditional:
  case NodeKind::ConditionalOrValue: {
    std::optional<bool> c = condition(n.a);
    const bool was_live = is_live;
    is_live = was_live && c != false;
    if (n.is(NodeKind::Conditional))
      expression(n.b);
    const bool after_true = is_live;
    is_live = was_live && c != true;
    expression(n.is(NodeKind::Conditional) ? n.c : n.b);
    is_live |= after_true;
    return;
  }
  case NodeKind::Call:
  case NodeKind::BuiltinCall: {
    forEachOperand(body, n, [&](NodeId o) { expression(o); });
    bool is_noreturn = false;
    if (n.is(NodeKind::Call)) {
      const Node &callee = body[n.a];
      is_noreturn = callee.type.element()->is_noreturn;
      const Decl *d = callee.is(NodeKind::VirtualCallee)                                   ? callee.decl
                      : callee.is(NodeKind::Decay) && body[callee.a].is(NodeKind::DeclRef) ? body[callee.a].decl
                                                                                           : nullptr;
      if (d)
        is_noreturn |= as<Entity>(d)->attrs.is_noreturn;
    } else {
      const Builtin b = Builtin(n.extra);
      is_noreturn = b == Builtin::unreachable || b == Builtin::trap || b == Builtin::longjmp;
    }
    if (is_noreturn)
      end();
    break;
  }
  case NodeKind::StatementExpr:
    statement(n.a);
    return operand(n.b);
  case NodeKind::Throw:
    operand(n.a);
    return end();
  case NodeKind::Construct:
  case NodeKind::Destroy:
    forEachOperand(body, n, [&](NodeId o) { expression(o); });
    if (n.decl && as<Function>(n.decl)->attrs.is_noreturn)
      end();
    break;
  case NodeKind::Cast:
    // (void)x is there to silence warnings.
    if (n.type->isVoid() && body[n.a].is(NodeKind::DeclRef))
      return;
    return expression(n.a);
  default:
    forEachOperand(body, n, [&](NodeId o) { expression(o); });
  }
  if (n.type && !n.isLValue())
    create(n.type);
}

std::optional<bool> Walker::condition(NodeId id) {
  const Node &n = body[id];
  if (n.is(NodeKind::LogicalAnd) || n.is(NodeKind::LogicalOr))
    return logical(n);
  expression(id);
  return n.is(NodeKind::IntConst) ? n.int_value != 0 : Evaluator(body, /*reads_const=*/true).asCondition(id);
}

// Returns the value of "&&" or "||" if it is known. One operand can decide it: "p() || true".
std::optional<bool> Walker::logical(const Node &n) {
  const std::optional<bool> left = condition(n.a);
  const bool decisive = n.is(NodeKind::LogicalOr), was_live = is_live;
  if (left == decisive)
    is_live = false;
  const std::optional<bool> right = condition(n.b);
  if (left != !decisive)
    is_live = was_live;
  if (left == decisive || right == decisive)
    return decisive;
  return left && right ? std::optional(!decisive) : std::nullopt;
}

// The label that `step` only jumps to, as "({ goto l; })" does, or null.
const Decl *Walker::jumpOf(NodeId step) const {
  while (step != NodeId::None) {
    const Node &n = body[step];
    if (n.is(NodeKind::Goto))
      return n.decl;
    if (n.is(NodeKind::Block) && body.list(n).size() == 1)
      step = body.list(n)[0];
    else if (n.is(NodeKind::StatementExpr) || n.is(NodeKind::Cast) || n.is(NodeKind::FullExpr))
      step = n.a;
    else
      return nullptr;
  }
  return nullptr;
}

void Walker::loop(NodeId test, NodeId step, NodeId inner, bool is_do) {
  // scoped_cond_guard() of Linux jumps from the step of a "for" to a "break" in the body. The step runs only if the body
  // completes, so that jump alone does not make the label reachable.
  const Decl *const outer_step_label = std::exchange(step_label, jumpOf(step));
  loops.push_back(++num_loops);
  std::optional<bool> c = true;
  if (!is_do && test != NodeId::None)
    c = condition(test);
  bool leaves = is_live && c != true;
  is_live &= c != false;
  breaks.push_back({}), continues.push_back({});
  statement(inner);
  is_live |= continues.back().is_continue_reached;
  if (is_do) {
    c = condition(test);
    leaves = is_live && c != true;
  }
  const bool steps = step_label && is_live;
  operand(step);
  is_live = leaves || steps || breaks.back().is_break_reached;
  step_label = outer_step_label;
  breaks.pop_back(), continues.pop_back();
  loops.pop_back();
}

// Whether each constant of the enumeration has a case.
bool Walker::coversEnumeration(const Node &n) const {
  NodeId id = n.a;
  while (body[id].is(NodeKind::Cast))
    id = body[id].a;
  const Type *type = body[id].type->canonical;
  if (type->kind != TypeKind::Enum)
    return false;
  return std::ranges::all_of(type->enumeration->constants,
                             [&](const EnumConstant *constant) { return caseOf(n, constant->value) != NodeId::None; });
}

NodeId Walker::caseOf(const Node &n, __int128 value) const {
  NodeId default_case = NodeId::None;
  for (NodeId c = n.c; c != NodeId::None; c = body[c].d) {
    const NodeId low = body[c].b, high = body[c].c == NodeId::None ? low : body[c].c;
    if (low == NodeId::None)
      default_case = c;
    else if (__int128(body[low].int_value) <= value && value <= __int128(body[high].int_value))
      return c;
  }
  return default_case;
}

void Walker::switchOn(const Node &n) {
  expression(n.a);
  ConstantValue value;
  const bool is_constant = Evaluator(body).evaluate(n.a, value) && value.kind == ConstantValue::Int;
  const NodeId taken = is_constant ? caseOf(n, value.bits) : NodeId::None;
  bool has_default = is_constant ? taken != NodeId::None : coversEnumeration(n);
  for (NodeId c = n.c; c != NodeId::None && !is_constant; c = body[c].d)
    has_default |= body[c].b == NodeId::None;
  switches.push_back({is_live && (!is_constant || has_default), taken});
  const bool skips = is_live && !has_default;
  is_live = false;
  breaks.push_back({});
  statement(n.b);
  is_live |= skips || breaks.back().is_break_reached;
  breaks.pop_back();
  switches.pop_back();
}

void Walker::statement(NodeId id) {
  const Node &n = body[id];
  const bool is_after_label = !switches.empty() && std::exchange(switches.back().is_after_label, false);
  switch (n.kind) {
  case NodeKind::Null:
    if (!switches.empty())
      switches.back().is_after_label = is_after_label;
    // [[fallthrough]] ends the path: the next label is where it means to go, also out of a branch of an "if".
    is_live &= !n.extra;
    return;
  case NodeKind::Block:
    for (NodeId s : body.list(n))
      statement(s);
    return;
  case NodeKind::If: {
    std::optional<bool> c = condition(n.a);
    const bool was_live = is_live;
    is_live = was_live && c != false;
    statement(n.b);
    const bool after_true = is_live;
    is_live = was_live && c != true;
    if (n.c != NodeId::None)
      statement(n.c);
    is_live |= after_true;
    if (!switches.empty())
      switches.back().is_after_label = false;
    return;
  }
  case NodeKind::While:
    return loop(n.a, NodeId::None, n.b, false);
  case NodeKind::Do:
    return loop(n.b, NodeId::None, n.a, true);
  case NodeKind::For:
    if (n.a != NodeId::None)
      statement(n.a);
    return loop(n.b, n.c, n.d, false);
  case NodeKind::Switch:
    return switchOn(n);
  case NodeKind::Case: {
    if (switches.empty())
      return;
    if (options.implicit_fallthrough && is_live && !is_after_label)
      out.push_back({n.loc, "unannotated fall-through between switch labels", "implicit-fallthrough"});
    if (const NodeId taken = switches.back().taken; taken == NodeId::None || taken == id)
      is_live |= switches.back().is_live;
    switches.back().is_after_label = true;
    return statement(n.a);
  }
  case NodeKind::LabelStatement:
    // A goto that comes later can lead here.
    if (auto *l = as<Label>(n.decl);
        (l->is_used && l != step_label) || (l->is_address_taken && body.has_computed_goto))
      is_live = has_labels = true;
    // As clang, do not warn about the fall-through into "label: case 1:".
    if (!switches.empty() && (body[n.a].is(NodeKind::Case) || body[n.a].is(NodeKind::LabelStatement)))
      switches.back().is_after_label = true;
    return statement(n.a);
  case NodeKind::IndirectGoto:
    expression(n.a);
    is_live = false;
    return;
  case NodeKind::Goto:
    if (is_live && n.decl == step_label)
      step_label = nullptr;
    is_live = false;
    return;
  case NodeKind::Break:
    if (!breaks.empty())
      breaks.back().is_break_reached |= is_live;
    is_live = false;
    return;
  case NodeKind::Continue:
    if (!continues.empty())
      continues.back().is_continue_reached |= is_live;
    is_live = false;
    return;
  case NodeKind::Return:
  case NodeKind::CoReturn:
    operand(n.a);
    return end();
  case NodeKind::CoroutineBody:
    return statement(n.a);
  case NodeKind::LoopBody:
    statement(n.a);
    is_live |= continues.back().is_continue_reached;
    return operand(n.b);
  case NodeKind::Try: {
    const bool was_live = is_live;
    statement(n.a);
    bool is_end_live = is_live;
    for (NodeId h : body.list(n)) {
      is_live = was_live;
      statement(body.handlers[uint32_t(body[h].a)].block);
      is_end_live |= is_live;
    }
    is_live = is_end_live;
    return;
  }
  case NodeKind::Declare: {
    operand(n.b), operand(n.a);
    const Variable &v = *as<Variable>(n.decl);
    if (v.is_local)
      create(v.type);
    if (options.uninitialized && n.a == NodeId::None && v.type->isScalar() && !v.type.isVolatile() && v.is_local)
      variables[&v] = {num_loops};
    return;
  }
  case NodeKind::Asm: {
    const AsmStatement &s = body.assembly[uint32_t(n.a)];
    for (const AsmOperand &i : s.inputs)
      expression(i.value);
    for (const AsmOperand &o : s.outputs)
      object(o.value, false);
    has_labels |= !s.labels.empty();
    return;
  }
  case NodeKind::ForScope:
    return;
  case NodeKind::Unreachable:
    is_live = false;
    return;
  default:
    return expression(id);
  }
}

void Walker::run() {
  statement(body.root);
  const QualType result = f.type.element();
  const bool returns_void = body.coroutine ? body.coroutine->fallthrough != NodeId::None : result->isVoid();
  const std::string kind = f.parent && f.parent->is_lambda ? "non-void lambda"
                           : body.coroutine                ? "non-void coroutine"
                                                           : "non-void function";
  if (options.return_type && is_live && !returns_void && !f.is_main && !f.attrs.is_noreturn)
    out.push_back({f.end_loc,
                   kind + (has_exit ? " does not return a value in all control paths" : " does not return a value"),
                   "return-type"});
  // With labels, order in the source says too little.
  if (!has_labels)
    for (auto &[d, s] : variables)
      if (s.read)
        out.push_back(
            {s.read, "variable '" + std::string(d->name->name) + "' is uninitialized when used here", "uninitialized"});
}

void findWarnings(const Function &f, const Body &body, const WarningOptions &options, std::vector<Warning> &out) {
  Walker(f, body, options, out).run();
}
} // namespace lamvil::hir
