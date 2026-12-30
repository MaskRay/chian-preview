//===- Statements.cpp - Blocks, loops, local declarations -----------------===//
#include "Front/Unit.h"

namespace lamvil::front {
namespace {
// A scope of the body. What protects the code behind a declaration ends with it.
class BlockScope {
  BodyState &s;
  const uint32_t outer, region;
  const size_t num_bounds;

public:
  const uint32_t number;
  explicit BlockScope(BodyState &s)
      : s(s), outer(s.scope), region(s.region), num_bounds(s.outside_bounds.size()),
        number(s.body.scopes.push({outer, s.body.scopes[outer].depth + 1})) {
    s.scope = number;
  }
  BlockScope(const BlockScope &) = delete;
  ~BlockScope() {
    s.scope = outer, s.region = region;
    for (; s.outside_bounds.size() != num_bounds; s.outside_bounds.pop_back())
      s.outside_bounds.back().first->type = s.outside_bounds.back().second;
  }
};
} // namespace

// What has it depends on parameters that are open: nothing more is known.
static bool isOpen(const Cx &cx, NodeId e) { return Nodes::isOpen(cx, e); }

static std::string decimal(__int128 v) { return v > 0 ? std::to_string(uint64_t(v)) : std::to_string(int64_t(v)); }

// From here to the end of the scope no jump may lead in from outside.
void Statements::protect(BodyState &s) {
  if (s.regions.empty())
    s.regions.push_back(0);
  s.regions.push_back(s.region);
  s.region = s.regions.size() - 1;
}

bool Statements::checkJumps(const Cx &cx) {
  bool is_valid = true;
  for (const BodyState::Jump &j : cx.state->jumps) {
    uint32_t r = j.region;
    while (r > j.label->region)
      r = cx.state->regions[r];
    if (j.label->is_defined && r != j.label->region) {
      cx.fail(j.loc, "cannot jump from this goto statement to its label");
      is_valid = false;
      if (!cx.errors->goOn())
        break;
    }
  }
  return is_valid;
}

// The label may be in a statement with an error, which was not looked at.
static bool isLabelIn(const Cx &cx, const StmtTree &body, const Identifier *name) {
  for (const Token *p = cx.base + body.extent.first, *const end = cx.base + body.extent.last; p < end; ++p)
    if (p->is(Tok::Identifier) && p->ident == name && p[1].is(Tok::Colon))
      return true;
  return false;
}

bool Statements::checkLabels(const Cx &cx, const StmtTree &body, bool has_error) {
  bool is_valid = true;
  for (const auto &[name, label] : cx.state->labels)
    if (!label->is_defined && !(has_error && isLabelIn(cx, body, label->name))) {
      cx.fail(label->loc, "use of undeclared label '" + std::string(label->name->name) + "'");
      is_valid = false;
      if (!cx.errors->goOn())
        return false;
    }
  return checkJumps(cx) && is_valid;
}

void Statements::flushSizes(const Cx &cx, SmallVector<NodeId> &out) {
  SmallVector<NodeId> &sizes = cx.state->pending_sizes;
  out.insert(out.end(), sizes.begin(), sizes.end());
  sizes.clear();
}

NodeId Statements::labelled(const Cx &cx, NodeId s, uint32_t first_label) {
  if (s != Bad && cx.state->num_labels != first_label)
    cx.node(s).flags |= Node::HasLabel;
  return s;
}

//===----------------------------------------------------------------------===//
// Functions and blocks
//===----------------------------------------------------------------------===//

NodeId Statements::functionBody(const Cx &cx, Fn &f, const FunctionTree &tree) {
  BodyState &state = *cx.state;
  const StmtTree &body = *tree.body;
  const SourceLoc loc = cx.loc(body.extent);
  // The body would have to call std::unexpected for other exceptions.
  if (tree.type->function->may_throw)
    return cx.unsupported(loc, "dynamic exception specifications"), Bad;
  u.classes.createThis(f);
  u.decls.makeParameters(f);
  size_t num_params = 0, num_packs = 0;
  bool is_valid = true;
  for (const ParamTree *p : tree.params) {
    if (p->is_pack && num_packs < f.packs.size()) {
      PackDecl *pack = f.packs[num_packs++];
      num_params += pack->elements.size();
      if (p->symbol)
        setEntity(cx, *p->symbol, pack);
    } else if (num_params < f.params.size()) {
      Variable *v = f.params[num_params++];
      if (p->symbol)
        setEntity(cx, *p->symbol, v);
    }
  }
  for (Variable *p : f.params) {
    p->function = &f;
    if ((p->type->isRecord() || !u.options.lang.isCXX()) && !u.nodes.requireComplete(cx, p->type, p->loc)) {
      is_valid = false;
      if (!cx.errors->goOn())
        return Bad;
    }
  }
  const QualType result = f.type.element();
  const bool is_deduced = u.init.containsAuto(result);
  if (!result->isVoid() && !is_deduced && !result->isReference() && !u.nodes.requireComplete(cx, result, f.loc))
    return Bad;

  if (state.body.scopes.empty())
    state.body.scopes.push({0, 0});
  state.result_pattern = is_deduced ? result : u.types.voidType();
  SmallVector<NodeId> statements;
  flushSizes(cx, statements);
  // C++: the type of a parameter does not have the bound of its array.
  for (const ParamTree *p : tree.params) {
    const ExprTree *const bound = p->type->kind == TypeTreeKind::Array && !p->is_pack ? p->type->value : nullptr;
    if (!bound || !u.options.lang.isCXX() || Expressions::isDependent(cx, bound->mask))
      continue;
    const NodeId e = u.operators.contextualInteger(cx, u.exprs.check(cx, *bound));
    if (e == Bad)
      return Bad;
    if (__int128 size; !u.constants.constantInteger(cx, e, size))
      statements.push_back(u.init.fullExpression(cx, u.nodes.toVoid(cx, e)));
    if (cx.failed())
      return Bad;
  }
  const bool is_constructor = f.function_kind == FunctionKind::Constructor;
  const bool is_structor = is_constructor || f.function_kind == FunctionKind::Destructor;
  if (is_constructor ? !u.classes.initializeMembers(cx, f, tree.inits, statements)
                     : is_structor && !u.classes.destroyMembers(cx, f, statements)) {
    is_valid = false;
    if (!cx.errors->goOn())
      return Bad;
  }
  f.end_loc = cx.base[body.extent.last].loc;
  const bool is_try = body.kind == StmtKind::Try;
  state.is_function_tried = is_try;
  const uint32_t outer_region = state.region;
  NodeId root = blockItems(cx, is_try ? *body.body : body, 0, nullptr);
  state.is_function_tried = false;
  if (root == Bad || !is_valid) {
    if (cx.errors->goOn())
      checkLabels(cx, body, /*has_error=*/true);
    return Bad;
  }
  if (!statements.empty()) {
    statements.push_back(root);
    root = u.classes.block(cx, statements, 0, loc);
  }
  if (is_try) {
    state.region = outer_region;
    root = handlers(cx, body, root, is_structor, loc);
  }
  if (root == Bad || !u.operators.captureConstants(cx))
    return Bad;
  if (!checkLabels(cx, body, /*has_error=*/false))
    return Bad;
  state.body.root = root;
  u.classes.finishFunction(cx, f);
  return root;
}

// Behind [[fallthrough]]; there has to be a label of the same switch. Not all ways out of a block are looked at.
static bool checkFallthrough(const Cx &cx, const StmtTree &s) {
  const auto &switches = cx.state->switches;
  if (switches.empty())
    return cx.failTo(cx.loc(s.extent), "fallthrough annotation is outside switch statement");
  const Token *const next = cx.base + s.extent.last + 1, *const end = switches.back().end;
  // Before the first label it is never reached. The end of a switch may be in front of a label of the one around it.
  if (switches.back().first_case == NodeId::None || (switches.size() > 1 && next == end))
    return true;
  auto fail = [&] {
    return cx.failTo(cx.loc(s.extent), "fallthrough annotation does not directly precede switch label");
  };
  // The body of a loop goes on with the loop.
  const Token *before = cx.base + s.extent.first - 1;
  for (int depth = 0; before->is(Tok::RParen) || depth; --before)
    if (depth += before->is(Tok::RParen) - before->is(Tok::LParen); !depth) {
      if (before[-1].is(Tok::While) || before[-1].is(Tok::For))
        return fail();
      break;
    }
  const Token *p = next;
  while (p->is(Tok::RBrace) && p != end)
    ++p;
  const bool is_label = p->is(Tok::Case) || p->is(Tok::Default) || p->is(Tok::Else) || p->is(Tok::Attribute) ||
                        p->is(Tok::LBracket) || p->is(Tok::PragmaBegin) ||
                        (p->is(Tok::Identifier) && p[1].is(Tok::Colon));
  return (p != next ? p != end : is_label) || fail();
}

static bool isLabel(StmtKind k) { return k == StmtKind::Case || k == StmtKind::Default || k == StmtKind::Label; }

bool Statements::item(const Cx &cx, const StmtTree &s, SmallVector<NodeId> &out) {
  if (s.kind == StmtKind::Declaration)
    return declarations(cx, s.decls, out);
  const NodeId n = check(cx, s);
  if (n == Bad)
    return false;
  flushSizes(cx, out);
  out.push_back(n);
  // case 1: int x;
  const StmtTree *inner = &s;
  while (isLabel(inner->kind) && inner->body)
    inner = inner->body;
  return inner == &s || inner->kind != StmtKind::Declaration || declarations(cx, inner->decls, out);
}

// Of the expression at the end of a statement expression.
NodeId Statements::lastValue(const Cx &cx, const ExprTree &tree) {
  const NodeId e = u.exprs.check(cx, tree);
  if (e == Bad || isOpen(cx, e))
    return e;
  if (!u.options.lang.isCXX())
    return e;
  const QualType type = cx.typeOf(e);
  return u.init.fullExpression(cx, type->isRecord() && cx.node(e).isLValue()
                                       ? u.init.convertCopy(cx, type.unqualified(), e, "copying", cx.locOf(e))
                                       : u.nodes.rvalue(cx, e));
}

// `value`: gets that of the last statement if it is an expression.
NodeId Statements::blockItems(const Cx &cx, const StmtTree &b, uint32_t scope, NodeId *value) {
  BodyState &state = *cx.state;
  const SourceLoc loc = cx.loc(b.extent);
  const size_t num_outer_labels = state.local_labels.size();
  const uint32_t first_label = state.num_labels;
  for (Identifier *name : b.labels)
    state.local_labels.push_back({name, u.create<Label>(DeclKind::Label, loc, name, {})});
  SmallVector<NodeId> statements;
  statements.reserve(b.list.size());
  bool is_valid = true;
  for (size_t i = 0; i != b.list.size(); ++i) {
    const StmtTree &s = *b.list[i];
    const bool is_last = i + 1 == b.list.size();
    cx.errors->begin();
    if (value && is_last && isLabel(s.kind)) {
      const StmtTree *inner = &s;
      while (isLabel(inner->kind) && inner->body)
        inner = inner->body;
      state.last_value = inner->kind == StmtKind::Expression ? inner->value : nullptr;
    }
    bool is_good;
    if (value && is_last && s.kind == StmtKind::Expression) {
      *value = lastValue(cx, *s.value);
      flushSizes(cx, statements);
      is_good = *value != Bad;
    } else if ((is_good = item(cx, s, statements)) && value && is_last && s.kind != StmtKind::Declaration) {
      // The value can be behind a label; without one it is a statement like the others.
      const NodeId last = statements.back();
      if (isExpression(cx.node(last).kind)) {
        *value = last;
        statements.pop_back();
      } else if (std::exchange(state.last_value, nullptr)) {
        NodeId label = last;
        while (!isExpression(cx.node(cx.node(label).a).kind))
          label = cx.node(label).a;
        const NodeId null = u.classes.statement(cx, NodeKind::Null, cx.locOf(last));
        *value = std::exchange(cx.node(label).a, null);
      }
    }
    if (is_good)
      continue;
    is_valid = false;
    // The next statement can have an error of its own.
    if (!Classes::goOn(cx) || std::exchange(state.is_cut, false))
      break;
  }
  // They are not visible outside, but the function has to check them.
  for (size_t i = num_outer_labels; i != state.local_labels.size(); ++i)
    state.labels.push_back({nullptr, state.local_labels[i].second});
  state.local_labels.resize(num_outer_labels);
  return is_valid ? labelled(cx, u.classes.block(cx, statements, scope, loc), first_label) : Bad;
}

template <class F> NodeId Statements::scoped(const Cx &cx, SourceLoc loc, F fn) {
  const uint32_t first_label = cx.state->num_labels;
  const BlockScope scope(*cx.state);
  SmallVector<NodeId> statements;
  if (!fn(statements))
    return Bad;
  if (statements.size() == 1 && !cx.node(statements[0]).is(NodeKind::Declare))
    return statements[0];
  return labelled(cx, u.classes.block(cx, statements, scope.number, loc), first_label);
}

NodeId Statements::controlled(const Cx &cx, const StmtTree &s) {
  if (s.kind == StmtKind::Block)
    return check(cx, s);
  return scoped(cx, cx.loc(s.extent), [&](SmallVector<NodeId> &out) { return item(cx, s, out); });
}

NodeId Statements::statementExpression(const Cx &cx, const StmtTree &block, SourceLoc loc) {
  BodyState &state = *cx.state;
  // In a class or the bound of an array: the body is only that of the expression.
  if (state.body.scopes.empty())
    state.body.scopes.push({0, 0});
  NodeId value = NodeId::None, statements;
  const size_t first_node = cx.body().nodes.size();
  {
    const BlockScope scope(state);
    protect(state);
    statements = blockItems(cx, block, scope.number, &value);
  }
  if (statements == Bad)
    return Bad;
  if (value != NodeId::None) {
    const QualType type = cx.typeOf(value);
    value = type->isRecord() && u.options.lang.isCXX()
                ? u.init.convertCopy(cx, type.unqualified(), value, "copying", loc)
                : u.nodes.rvalue(cx, value);
    if (value == Bad)
      return Bad;
  } else {
    // Without a statement that has an error, it could have a value.
    for (size_t i = first_node; i != cx.body().nodes.size(); ++i)
      if (isOpen(cx, NodeId(i)))
        return u.nodes.open(cx, loc);
  }
  const QualType type = value == NodeId::None ? u.types.voidType() : cx.typeOf(value).unqualified();
  return u.nodes.add(cx, NodeKind::StatementExpr, type, loc, statements, value);
}

NodeId Statements::check(const Cx &cx, const StmtTree &s) {
  BodyState &state = *cx.state;
  const SourceLoc loc = cx.loc(s.extent);
  switch (s.kind) {
  case StmtKind::Null: {
    if (s.is_fallthrough && !checkFallthrough(cx, s))
      return Bad;
    const NodeId n = u.classes.statement(cx, NodeKind::Null, loc);
    cx.node(n).extra = s.is_fallthrough;
    return n;
  }
  case StmtKind::Expression: {
    if (s.value == state.last_value)
      return lastValue(cx, *s.value);
    const NodeId e = u.exprs.check(cx, *s.value);
    return e == Bad || isOpen(cx, e) || !u.options.lang.isCXX() ? e : u.init.fullExpression(cx, u.nodes.toVoid(cx, e));
  }
  case StmtKind::Declaration: {
    SmallVector<NodeId> statements;
    return declarations(cx, s.decls, statements) ? u.classes.block(cx, statements, state.scope, loc) : Bad;
  }
  case StmtKind::Block: {
    const BlockScope scope(state);
    return blockItems(cx, s, scope.number, nullptr);
  }
  case StmtKind::If:
    return ifStatement(cx, s, loc);
  case StmtKind::Switch:
    return switchStatement(cx, s, loc);
  case StmtKind::While:
    return whileStatement(cx, s, loc);
  case StmtKind::Do: {
    const uint32_t first_label = state.num_labels;
    ++state.num_loops;
    const NodeId b = u.nodes.orOpen(cx, controlled(cx, *s.body), loc);
    --state.num_loops;
    const NodeId c = b == Bad ? Bad : loopCondition(cx, *s.value);
    return c == Bad ? Bad : labelled(cx, u.classes.statement(cx, NodeKind::Do, loc, b, c), first_label);
  }
  case StmtKind::For:
    return forStatement(cx, s, loc);
  case StmtKind::RangeFor:
    return rangeFor(cx, s, loc);
  case StmtKind::Case:
  case StmtKind::Default:
    return caseStatement(cx, s, loc);
  case StmtKind::Label: {
    Label *label = labelNamed(cx, s.word, loc, /*is_use=*/false);
    if (label->is_defined)
      return cx.fail(loc, "redefinition of label '" + std::string(s.word->name) + "'");
    label->is_defined = true;
    label->loc = loc;
    label->scope = state.scope;
    label->region = state.region;
    ++state.num_labels;
    const NodeId part = labelledPart(cx, s, loc);
    if (part == Bad)
      return Bad;
    const NodeId r = u.classes.statement(cx, NodeKind::LabelStatement, loc, part);
    cx.node(r).decl = label;
    cx.node(r).flags |= Node::HasLabel;
    return r;
  }
  case StmtKind::Goto:
  case StmtKind::IndirectGoto:
    return gotoStatement(cx, s, loc);
  case StmtKind::Break:
  case StmtKind::Continue: {
    const bool is_break = s.kind == StmtKind::Break;
    if (!state.num_loops && !(is_break && !state.switches.empty()))
      return cx.fail(loc, is_break ? "'break' statement not in loop or switch statement"
                                   : "'continue' statement not in loop statement");
    return u.classes.statement(cx, is_break ? NodeKind::Break : NodeKind::Continue, loc);
  }
  case StmtKind::Return: {
    const NodeId e = s.value ? u.exprs.check(cx, *s.value) : NodeId::None;
    return e == Bad ? Bad : returnValue(cx, e, loc);
  }
  case StmtKind::Try:
    return tryStatement(cx, s, loc);
  case StmtKind::Asm:
    return asmStatement(cx, *s.assembly, loc);
  }
  return cx.unsupported(loc, "statement");
}

//===----------------------------------------------------------------------===//
// Conditions
//===----------------------------------------------------------------------===//

// What is in front of a condition or a range, with its semicolon.
bool Statements::initStatement(const Cx &cx, const StmtTree *s, SmallVector<NodeId> &out) {
  if (!s || s->kind == StmtKind::Null)
    return true;
  if (!u.options.lang.isCXX() && s->kind == StmtKind::Expression) {
    const NodeId e = u.nodes.toVoid(cx, u.exprs.check(cx, *s->value));
    if (e != Bad)
      out.push_back(e);
    return e != Bad;
  }
  return item(cx, *s, out);
}

// The value; a declaration goes to `out`.
NodeId Statements::condition(const Cx &cx, const StmtTree &s, bool is_switch, SmallVector<NodeId> &out) {
  if (!u.options.lang.isCXX()) {
    if (!s.condition.value)
      return cx.fail(cx.loc(s.extent), "expected expression");
    return is_switch ? u.nodes.orOpen(cx, u.nodes.rvalue(cx, u.exprs.check(cx, *s.condition.value)), cx.loc(s.extent))
                     : loopCondition(cx, *s.condition.value);
  }
  NodeId e;
  if (DeclTree *d = s.condition.variable) {
    const SourceLoc loc = cx.loc(d->extent);
    if (d->kind != DeclTreeKind::Variable)
      return cx.unsupported(loc, "structured binding in a condition");
    auto &t = *as<VariableTree>(d);
    if (t.style == InitStyle::None || t.style == InitStyle::Direct)
      return cx.fail(loc, "variable declaration in condition must have an initializer");
    Var *v = declareVariable(cx, t);
    if (!v || !initializeVariable(cx, *v, t, NodeId::None, out))
      return u.nodes.orOpen(cx, Bad, loc);
    e = u.operators.nameVariable(cx, *v, loc);
  } else {
    e = u.operators.resolveName(cx, u.exprs.check(cx, *s.condition.value));
  }
  if (e != Bad && !isOpen(cx, e))
    e = u.init.fullExpression(cx, is_switch ? u.operators.contextualInteger(cx, e) : u.init.contextualBool(cx, e));
  return u.nodes.orOpen(cx, e, cx.loc(s.extent));
}

// That of "do".
NodeId Statements::loopCondition(const Cx &cx, const ExprTree &tree) {
  const NodeId e = u.exprs.check(cx, tree);
  if (!u.options.lang.isCXX() && e != Bad && !isOpen(cx, e))
    return u.nodes.orOpen(cx, u.exprs.withSizes(cx, u.nodes.condition(cx, e), 0), cx.loc(tree.extent));
  return e == Bad || isOpen(cx, e) ? u.nodes.orOpen(cx, e, cx.loc(tree.extent))
                                   : u.init.fullExpression(cx, u.init.contextualBool(cx, e));
}

NodeId Statements::ifStatement(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  BodyState &state = *cx.state;
  if (s.is_consteval) {
    auto part = [&](const StmtTree &b, bool is_known) {
      Cx inner = cx;
      inner.is_immediate |= is_known;
      const uint32_t outer_region = state.region;
      protect(state);
      const NodeId n = controlled(inner, b);
      state.region = outer_region;
      return n;
    };
    const uint32_t first_label = state.num_labels;
    const QualType type = u.types.get(TypeKind::Bool);
    NodeId c = u.builtins.builtinNode(cx, Builtin::is_constant_evaluated, type, {}, loc);
    if (s.is_negated)
      c = u.nodes.add(cx, NodeKind::LogicalNot, type, loc, c);
    const NodeId a = part(*s.body, !s.is_negated);
    const NodeId b = a != Bad && s.other ? part(*s.other, s.is_negated) : NodeId::None;
    return anyBad(a, b) ? Bad : labelled(cx, u.classes.statement(cx, NodeKind::If, loc, c, a, b), first_label);
  }
  return scoped(cx, loc, [&](SmallVector<NodeId> &out) {
    if (!initStatement(cx, s.init, out))
      return false;
    const uint32_t first_label = state.num_labels;
    const NodeId c = condition(cx, s, false, out);
    if (c == Bad)
      return false;
    if (s.is_constexpr && !isOpen(cx, c)) {
      __int128 value = 0;
      if (!u.constants.constantInteger(cx, c, value))
        return u.constants.failTo(cx, loc, "constexpr if condition is not a constant expression");
      protect(state);
      const StmtTree *taken = value ? s.body : s.other, *other = value ? s.other : s.body;
      if (!value && !discarded(cx, *other))
        return false;
      out.push_back(taken ? controlled(cx, *taken) : u.classes.statement(cx, NodeKind::Null, loc));
      return out.back() != Bad && (!value || !other || discarded(cx, *other));
    }
    // Behind an error in the condition nobody knows what an instance needs.
    Cx inner = cx;
    inner.is_discarded |= s.is_constexpr && cx.is_instance;
    const NodeId a = u.nodes.orOpen(cx, controlled(inner, *s.body), loc);
    const NodeId b = a != Bad && s.other ? controlled(inner, *s.other) : NodeId::None;
    if (anyBad(a, b))
      return false;
    out.push_back(labelled(cx, u.classes.statement(cx, NodeKind::If, loc, c, a, b), first_label));
    return true;
  });
}

// The statement that "if constexpr" does not take is only looked at for its errors, and not at all in an instance.
bool Statements::discarded(const Cx &cx, const StmtTree &s) {
  cx.state->has_discarded = true;
  if (!u.options.reads_all || !cx.function() || cx.is_instance || Classes::isInTemplate(*cx.function()) ||
      u.diags.sources.isSystem(cx.loc(s.extent)))
    return true;
  Cx inner = cx;
  inner.is_discarded = true;
  const uint32_t first_node = cx.body().nodes.size();
  const size_t num_returned = cx.state->returned.size();
  const NodeId n = controlled(inner, s);
  u.operators.markUnevaluated(cx, first_node);
  cx.state->returned.resize(std::min(cx.state->returned.size(), num_returned));
  return n != Bad;
}

//===----------------------------------------------------------------------===//
// Switches and labels
//===----------------------------------------------------------------------===//

NodeId Statements::switchStatement(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  BodyState &state = *cx.state;
  return scoped(cx, loc, [&](SmallVector<NodeId> &out) {
    if (!initStatement(cx, s.init, out))
      return false;
    const uint32_t first_label = state.num_labels;
    NodeId c = condition(cx, s, true, out);
    if (c == Bad)
      return false;
    const QualType type = isOpen(cx, c) ? u.types.intType() : cx.typeOf(c);
    if (!type->isInteger())
      return cx.failTo(loc, "statement requires expression of integer type ('" + u.print(type) + "' invalid)");
    // The labels of a scoped enumeration have its type.
    const bool is_scoped = type->isEnum() && type->enumeration->is_scoped;
    if (!isOpen(cx, c))
      c = is_scoped ? u.nodes.cast(cx, c, underlying(type)) : u.nodes.promote(cx, c);
    if (!u.options.lang.isCXX())
      c = u.exprs.withSizes(cx, c, 0);
    if (c == Bad)
      return false;
    const QualType promoted = isOpen(cx, c) ? type : cx.typeOf(c);
    state.switches.push_back({promoted,
                              isOpen(cx, c) ? cx.typeOf(c)
                              : is_scoped   ? type
                                            : promoted,
                              NodeId::None, NodeId::None, false, state.region, cx.base + s.body->extent.last});
    const NodeId b = controlled(cx, *s.body);
    const bool is_valid = b != Bad && (isOpen(cx, c) || checkCases(cx));
    const NodeId first = state.switches.back().first_case;
    state.switches.pop_back();
    if (!is_valid)
      return false;
    out.push_back(labelled(cx, u.classes.statement(cx, NodeKind::Switch, loc, c, b, first), first_label));
    return true;
  });
}

// Reports values of the innermost switch that come twice.
bool Statements::checkCases(const Cx &cx) {
  struct Range {
    __int128 low, high;
    SourceLoc loc;
  };
  std::vector<Range> ranges;
  for (NodeId i = cx.state->switches.back().first_case; i != NodeId::None; i = cx.node(i).d) {
    const Node n = cx.node(i);
    __int128 low = 0, high = 0;
    // Each instance looks at all.
    if ((n.b != NodeId::None && isOpen(cx, n.b)) || (n.c != NodeId::None && isOpen(cx, n.c)))
      return true;
    if (n.b == NodeId::None || !u.constants.constantInteger(cx, n.b, low))
      continue;
    high = low;
    if (n.c != NodeId::None && !u.constants.constantInteger(cx, n.c, high))
      continue;
    if (low <= high)
      ranges.push_back({low, high, n.loc});
  }
  std::ranges::sort(ranges, {}, &Range::low);
  const Range *last = nullptr;
  for (const Range &r : ranges) {
    // Of a value and a range, the range is reported.
    const bool is_range = r.low != r.high, was_range = last && last->low != last->high;
    if (last && r.low <= last->high)
      return cx.failTo(is_range == was_range ? std::max(r.loc, last->loc)
                       : is_range            ? r.loc
                                             : last->loc,
                       "duplicate case value '" + decimal(r.low) + "'");
    if (!last || r.high > last->high)
      last = &r;
  }
  return true;
}

// A converted constant expression.
NodeId Statements::caseValue(const Cx &cx, const ExprTree &tree) {
  const SourceLoc loc = cx.loc(tree.extent);
  const QualType type = cx.state->switches.back().type;
  QualType to = cx.state->switches.back().condition_type;
  if (!u.options.lang.isCXX()) {
    __int128 value = 0;
    return u.exprs.constant(cx, tree, value, "case value") ? u.nodes.constant(cx, value, type, loc) : Bad;
  }
  NodeId e = u.exprs.check(cx, tree);
  if (e == Bad || isOpen(cx, e))
    return e;
  if (cx.typeOf(e)->isRecord() && (e = u.operators.contextualInteger(cx, e)) == Bad)
    return Bad;
  const QualType from = cx.typeOf(e);
  if (to->kind == TypeKind::Dependent) {
    if (from->isEnum())
      return u.nodes.open(cx, loc);
    to = type;
  }
  const bool is_scoped = (from->isEnum() && from->enumeration->is_scoped) || to->isEnum();
  __int128 value = 0;
  if (from->isReal() && !from->isInteger())
    return cx.fail(loc, "conversion from '" + u.print(from) + "' to '" + u.print(to) +
                            "' is not allowed in a converted constant expression");
  if (!from->isInteger() || (is_scoped && !u.overloading.isSame(from.unqualified(), to.unqualified())))
    return cx.fail(loc, "value of type '" + u.print(from) + "' is not implicitly convertible to '" + u.print(to) + "'");
  if (!u.constants.constantInteger(cx, e, value))
    return u.constants.failTo(cx, loc, "case value is not a constant expression"), Bad;
  const NodeId result = u.nodes.constant(cx, value, type, loc);
  __int128 converted = 0;
  if (u.since(LangOptions::CXX11) && !u.options.narrowing && u.constants.constantInteger(cx, result, converted) &&
      converted != value) {
    cx.fail(loc,
            "case value evaluates to " + decimal(value) + ", which cannot be narrowed to type '" + u.print(to) + "'");
    return cx.errors->goOn() ? result : Bad;
  }
  return result;
}

NodeId Statements::caseStatement(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  BodyState &state = *cx.state;
  const bool is_default = s.kind == StmtKind::Default;
  if (state.switches.empty())
    return cx.fail(loc, is_default ? "'default' statement not in switch statement"
                                   : "'case' statement not in switch statement");
  if (state.region != state.switches.back().region)
    return cx.fail(loc, "cannot jump from switch statement to this case label");
  NodeId low = NodeId::None, high = NodeId::None;
  if (is_default) {
    if (std::exchange(state.switches.back().has_default, true))
      return cx.fail(loc, "multiple default labels in one switch");
  } else {
    low = caseValue(cx, *s.value);
    if (low != Bad && s.value_end)
      high = caseValue(cx, *s.value_end);
    if (anyBad(low, high))
      return Bad;
  }
  ++state.num_labels;
  const NodeId c = u.classes.statement(cx, NodeKind::Case, loc, NodeId::None, low, high);
  BodyState::Switch &around = state.switches.back();
  if (around.last_case == NodeId::None)
    around.first_case = c;
  else
    cx.node(around.last_case).d = c;
  around.last_case = c;
  const NodeId part = labelledPart(cx, s, loc);
  if (part == Bad)
    return Bad;
  cx.node(c).a = part;
  cx.node(c).flags |= Node::HasLabel;
  return c;
}

// What is behind a label. A declaration there is the next statement of the block.
NodeId Statements::labelledPart(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  if (!s.body || s.body->kind == StmtKind::Declaration)
    return u.classes.statement(cx, NodeKind::Null, loc);
  return check(cx, *s.body);
}

Label *Statements::labelNamed(const Cx &cx, Identifier *name, SourceLoc loc, bool is_use) {
  BodyState &state = *cx.state;
  auto find = [&]() -> Label * {
    for (size_t i = state.local_labels.size(); i--;)
      if (state.local_labels[i].first == name)
        return state.local_labels[i].second;
    for (const auto &[id, label] : state.labels)
      if (id == name)
        return label;
    state.labels.push_back({name, u.create<Label>(DeclKind::Label, loc, name, {})});
    return state.labels.back().second;
  };
  Label *label = find();
  label->is_used |= is_use;
  return label;
}

NodeId Statements::labelAddress(const Cx &cx, Identifier *name, SourceLoc loc) {
  if (!cx.function())
    return cx.fail(loc, "expected a label");
  Label *label = labelNamed(cx, name, loc, /*is_use=*/false);
  if (!std::exchange(label->is_address_taken, true)) {
    cx.body().taken_labels.push(label);
    label->number = cx.body().taken_labels.size();
  }
  const NodeId e = u.nodes.add(cx, NodeKind::LabelAddress, u.types.pointerTo(u.types.voidType()), loc);
  cx.node(e).decl = label;
  return e;
}

NodeId Statements::gotoStatement(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  if (s.kind == StmtKind::IndirectGoto) {
    NodeId e = u.nodes.rvalue(cx, u.exprs.check(cx, *s.value));
    if (e != Bad && !isOpen(cx, e))
      e = u.nodes.convert(cx, e, u.types.pointerTo(u.types.voidType().with(QualType::Const)), "a computed goto needs");
    cx.body().has_computed_goto = true;
    return e == Bad ? Bad : u.classes.statement(cx, NodeKind::IndirectGoto, loc, e);
  }
  Label *label = labelNamed(cx, s.word, loc);
  cx.state->jumps.push_back({label, cx.state->region, loc});
  const NodeId n = u.classes.statement(cx, NodeKind::Goto, loc);
  cx.node(n).decl = label;
  return n;
}

//===----------------------------------------------------------------------===//
// Loops
//===----------------------------------------------------------------------===//

// The condition declares a variable: it is made and destroyed in each iteration.
NodeId Statements::loopBody(const Cx &cx, SmallVector<NodeId> &declarations, NodeId c, NodeId step,
                            const StmtTree &body, uint32_t scope, SourceLoc loc) {
  const uint32_t first_label = cx.state->num_labels;
  ++cx.state->num_loops;
  NodeId b = controlled(cx, body);
  --cx.state->num_loops;
  if (b == Bad)
    return Bad;
  // The variables of the condition live until the step is done.
  if (step != NodeId::None)
    b = labelled(cx, u.classes.statement(cx, NodeKind::LoopBody, loc, b, step), first_label);
  const NodeId leave = u.classes.statement(cx, NodeKind::Break, loc);
  declarations.push_back(u.classes.statement(cx, NodeKind::If, loc, c, b, leave));
  return u.classes.block(cx, declarations, scope, loc);
}

NodeId Statements::whileStatement(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  BodyState &state = *cx.state;
  const uint32_t first_label = state.num_labels;
  SmallVector<NodeId> statements;
  if (!s.condition.variable) {
    const NodeId c = condition(cx, s, false, statements);
    if (c == Bad)
      return Bad;
    ++state.num_loops;
    const NodeId b = controlled(cx, *s.body);
    --state.num_loops;
    return b == Bad ? Bad : labelled(cx, u.classes.statement(cx, NodeKind::While, loc, c, b), first_label);
  }
  const BlockScope scope(state);
  const NodeId c = condition(cx, s, false, statements);
  const NodeId b = c == Bad ? Bad : loopBody(cx, statements, c, NodeId::None, *s.body, scope.number, loc);
  if (b == Bad)
    return Bad;
  const NodeId always = u.nodes.constant(cx, 1, u.types.get(TypeKind::Bool), loc);
  return labelled(cx, u.classes.statement(cx, NodeKind::While, loc, always, b), first_label);
}

NodeId Statements::forStatement(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  BodyState &state = *cx.state;
  const uint32_t first_label = state.num_labels;
  const BlockScope scope(state);
  SmallVector<NodeId> statements;
  if (!initStatement(cx, s.init, statements))
    return Bad;
  const NodeId init = statements.empty()       ? NodeId::None
                      : statements.size() == 1 ? statements[0]
                                               : u.classes.block(cx, statements, scope.number, loc);
  auto step_of = [&] {
    if (!s.value)
      return NodeId::None;
    const NodeId e = u.exprs.check(cx, *s.value);
    if (!u.options.lang.isCXX() && e != Bad && !isOpen(cx, e))
      return u.nodes.orOpen(cx, u.exprs.withSizes(cx, u.nodes.toVoid(cx, e), 0), loc);
    return e == Bad || isOpen(cx, e) ? u.nodes.orOpen(cx, e, loc) : u.init.fullExpression(cx, u.nodes.toVoid(cx, e));
  };
  NodeId c = NodeId::None, step = NodeId::None, b;
  if (s.condition.variable) {
    const BlockScope body_scope(state);
    SmallVector<NodeId> body_statements;
    c = condition(cx, s, false, body_statements);
    if (c == Bad || (step = step_of()) == Bad)
      return Bad;
    b = loopBody(cx, body_statements, c, step, *s.body, body_scope.number, loc);
    c = step = NodeId::None;
  } else {
    if (s.condition.value) {
      SmallVector<NodeId> none;
      c = condition(cx, s, false, none);
    }
    if (c == Bad || (step = step_of()) == Bad)
      return Bad;
    ++state.num_loops;
    b = controlled(cx, *s.body);
    --state.num_loops;
  }
  if (b == Bad)
    return Bad;
  const NodeId n = labelled(cx, u.classes.statement(cx, NodeKind::For, loc, init, c, step, b), first_label);
  u.classes.statement(cx, NodeKind::ForScope, loc, NodeId(scope.number));
  return n;
}

// A variable that the source does not name. `type` may be deduced. Null after an error.
Var *Statements::declareHidden(const Cx &cx, QualType type, NodeId value, SourceLoc loc, SmallVector<NodeId> &out) {
  if (value == Bad)
    return nullptr;
  Var *v = u.init.createLocal(cx, type, nullptr, loc);
  v->function = cx.function();
  Cx inner = cx;
  inner.initialized_variable = v;
  if (u.init.containsAuto(type) &&
      !u.init.deduceInitialized(inner, type, {&value, 1}, cx.node(value).is(NodeKind::BracedList), InitKind::Copy, loc))
    return nullptr;
  value = u.init.initialize(inner, type, value, InitKind::Copy, loc);
  if (value != NodeId::None)
    value = u.init.fullExpression(inner, value);
  if (value == Bad)
    return nullptr;
  v->type = type;
  out.push_back(declareNode(cx, v, value, loc));
  return v;
}

// begin or end of the object of a class: a member, or a function that its namespaces have.
NodeId Statements::rangeEnd(const Cx &cx, const Var &range, std::string_view name, bool is_member, SourceLoc loc) {
  const NodeId object = u.operators.nameVariable(cx, range, loc);
  if (object == Bad)
    return Bad;
  Identifier *const id = u.lookup.special(name);
  SmallVector<Decl *> found;
  if (is_member) {
    auto &c = static_cast<Class &>(*cx.typeOf(object)->record);
    if (!u.lookup.findMembers(cx, c, id, found, loc))
      return Bad;
    Overloads o;
    o.decls = u.arena.copy(std::span<Decl *const>(found)), o.naming = &c;
    SmallVector<NodeId> none;
    return u.operators.callCXX(cx, u.operators.nameDecl(cx, o, object, false, loc), none, loc);
  }
  SmallVector<Decl *> functions;
  u.lookup.byArguments(cx, id, {&object, 1}, found);
  u.overloading.collectOverloads(found, functions);
  if (functions.empty())
    return cx.fail(loc, "invalid range expression of type '" + u.print(cx.typeOf(object)) + "'; no viable '" +
                            std::string(name) + "' function available");
  Function *f = u.overloading.resolve(cx, functions, NodeId::None, {&object, 1}, {}, false, name, loc);
  return f ? u.operators.buildCall(cx, *f, NodeId::None, {&object, 1}, loc) : Bad;
}

NodeId Statements::rangeFor(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  BodyState &state = *cx.state;
  return scoped(cx, loc, [&](SmallVector<NodeId> &out) {
    const uint32_t first_label = state.num_labels;
    if (!initStatement(cx, s.init, out))
      return false;
    const uint32_t first_node = cx.body().nodes.size();
    // The range is read first: the declaration can take its type from it.
    const NodeId range = u.nodes.orOpen(cx, u.operators.resolveName(cx, u.exprs.check(cx, *s.value)), loc);
    if (range == Bad)
      return false;
    if (isOpen(cx, range)) {
      // The body can have errors, too.
      if ((u.hasErrors() || cx.is_discarded) && s.decls[0]->kind == DeclTreeKind::Variable) {
        const BlockScope scope(state);
        if (Var *v = declareVariable(cx, *as<VariableTree>(s.decls[0]))) {
          if (u.init.containsAuto(v->type))
            v->type = u.types.get(TypeKind::Dependent);
          ++state.num_loops;
          controlled(cx, *s.body);
          --state.num_loops;
        }
      }
      out.push_back(range);
      return true;
    }
    const Var *object = declareHidden(cx, u.types.referenceTo(u.types.get(TypeKind::Auto), true), range, loc, out);
    if (!object)
      return false;
    // C++23: all temporaries of the range live as long as the loop.
    if (u.since(LangOptions::CXX23))
      for (uint32_t i = first_node; i != cx.body().nodes.size(); ++i)
        if (const Node &n = cx.node(NodeId(i)); n.is(NodeKind::CompoundLiteral) && !(n.flags & Node::Unevaluated))
          if (auto *v = const_cast<Variable *>(static_cast<const Variable *>(n.decl)); v->is_temporary && v->is_local)
            v->is_extended = true;
    const QualType type = object->type.element();
    NodeId begin, end;
    if (type->isArray()) {
      if (type->is_unbounded || isVariable(type))
        return cx.unsupported(loc, "range-based for over an array of unknown size"), false;
      begin = u.nodes.rvalue(cx, u.operators.nameVariable(cx, *object, loc));
      const NodeId first = u.nodes.rvalue(cx, u.operators.nameVariable(cx, *object, loc));
      end = u.nodes.pointerAdd(cx, first, u.nodes.constant(cx, type->count, u.types.sizeType(), loc), false, loc);
    } else {
      if (!u.nodes.requireComplete(cx, type, loc))
        return false;
      if (type->isArithmetic() && !type->isEnum())
        return cx.failTo(loc, "invalid range expression of type '" + u.print(type) +
                                  "'; no viable 'begin' function available");
      auto has_member = [&](std::string_view name) {
        SmallVector<Decl *> found;
        return u.lookup.findMembers(cx, static_cast<Class &>(*type->record), u.lookup.special(name), found, loc) &&
               !found.empty();
      };
      const bool is_member = type->isRecord() && has_member("begin") && has_member("end");
      begin = rangeEnd(cx, *object, "begin", is_member, loc);
      end = begin == Bad ? Bad : rangeEnd(cx, *object, "end", is_member, loc);
    }
    const QualType automatic = u.types.get(TypeKind::Auto);
    const Var *first = anyBad(begin, end) ? nullptr : declareHidden(cx, automatic, begin, loc, out);
    const Var *last = first ? declareHidden(cx, automatic, end, loc, out) : nullptr;
    if (!last)
      return false;
    const NodeId a = u.operators.nameVariable(cx, *first, loc), b = u.operators.nameVariable(cx, *last, loc);
    const NodeId differs = u.operators.binaryOperator(cx, Tok::ExclaimEqual, a, b, loc);
    const NodeId c = u.init.fullExpression(cx, u.init.contextualBool(cx, differs));
    if (c == Bad)
      return false;
    const NodeId next = u.operators.updateCXX(cx, Tok::PlusPlus, u.operators.nameVariable(cx, *first, loc), loc, false);
    const NodeId step = u.init.fullExpression(cx, u.nodes.toVoid(cx, next));
    if (step == Bad)
      return false;
    const uint32_t outer = state.scope, scope = state.body.scopes.push({outer, state.body.scopes[outer].depth + 1});
    state.scope = scope;
    ++state.num_loops;
    const NodeId body = scoped(cx, loc, [&](SmallVector<NodeId> &statements) {
      DeclTree *d = s.decls[0];
      const NodeId element = u.operators.unaryCXX(cx, Tok::Star, u.operators.nameVariable(cx, *first, loc), loc);
      if (element == Bad)
        return false;
      if (d->kind == DeclTreeKind::Binding) {
        if (!bind(cx, *as<BindingTree>(d), element, &statements))
          return false;
      } else {
        auto &t = *as<VariableTree>(d);
        Var *v = declareVariable(cx, t);
        if (!v || !initializeVariable(cx, *v, t, element, statements))
          return false;
      }
      statements.push_back(controlled(cx, *s.body));
      return statements.back() != Bad;
    });
    --state.num_loops;
    state.scope = outer;
    if (body == Bad)
      return false;
    out.push_back(labelled(cx, u.classes.statement(cx, NodeKind::For, loc, NodeId::None, c, step, body), first_label));
    u.classes.statement(cx, NodeKind::ForScope, loc, NodeId(scope));
    return true;
  });
}

//===----------------------------------------------------------------------===//
// Exceptions and return
//===----------------------------------------------------------------------===//

NodeId Statements::tryStatement(const Cx &cx, const StmtTree &s, SourceLoc loc) {
  BodyState &state = *cx.state;
  const uint32_t first_label = state.num_labels, outer_region = state.region;
  const uint32_t outer_scope = std::exchange(state.try_scope, state.body.scopes.size());
  protect(state);
  const NodeId b = check(cx, *s.body);
  state.region = outer_region;
  state.try_scope = outer_scope;
  return b == Bad ? Bad : labelled(cx, handlers(cx, s, b, false, loc), first_label);
}

// `tried`: the block. `is_structor`: it is that of a constructor or destructor.
NodeId Statements::handlers(const Cx &cx, const StmtTree &s, NodeId tried, bool is_structor, SourceLoc loc) {
  BodyState &state = *cx.state;
  SmallVector<NodeId> list;
  for (const HandlerTree &h : s.handlers) {
    const SourceLoc handler_loc = cx.loc(h.extent);
    if (!h.variable && &h != &s.handlers.back())
      return cx.fail(handler_loc, "catch-all handler must come last");
    const BlockScope scope(state);
    protect(state);
    HandlerInfo info{NodeId::None, nullptr, NodeId::None, NodeId::None};
    QualType type = u.types.voidType();
    if (VariableTree *t = h.variable) {
      const SourceLoc variable_loc = cx.loc(t->extent);
      type = u.type_trees.of(cx, *t->type);
      if (!type)
        return Bad;
      type = u.type_trees.adjustParameter(type);
      const QualType caught = type->isReference() ? type.element() : type;
      if (type->kind == TypeKind::RValueReference)
        return cx.fail(variable_loc, "cannot catch exceptions by rvalue reference");
      if (caught->isVoid())
        return cx.fail(variable_loc, "cannot catch incomplete type 'void'");
      if (!u.nodes.requireComplete(cx, caught, variable_loc, "cannot catch incomplete type") ||
          (!type->isReference() && !u.classes.checkConcrete(cx, type, variable_loc)))
        return Bad;
      Var *v = u.init.createLocal(cx, type, t->name, variable_loc);
      v->tree = t, v->env = cx.env;
      v->function = cx.function();
      info.variable = v;
      if (type->isRecord()) {
        // It is a copy.
        const QualType own = type.unqualified();
        info.object = u.nodes.opaque(cx, u.types.pointerTo(own), variable_loc);
        const NodeId object = u.nodes.dereference(cx, info.object, variable_loc);
        info.init = u.init.fullExpression(cx, u.init.convertCopy(cx, own, object, "catching", variable_loc));
        if (info.init == Bad || !u.classes.useDestructor(cx, *type->record, variable_loc, "variable of type"))
          return Bad;
      }
      if (t->symbol)
        setEntity(cx, *t->symbol, v);
    }
    info.block = check(cx, *h.body);
    if (info.block == Bad)
      return Bad;
    list.push_back(u.nodes.add(cx, NodeKind::Handler, type, handler_loc, NodeId(state.body.handlers.push(info))));
  }
  const uint32_t first = state.body.lists.extend(list.size());
  std::copy(list.begin(), list.end(), state.body.lists.begin() + first);
  const NodeId n = u.classes.statement(cx, NodeKind::Try, loc, tried, NodeId(first), NodeId(list.size()));
  if (n != Bad)
    cx.node(n).extra = is_structor;
  return n;
}

NodeId Statements::returnValue(const Cx &cx, NodeId e, SourceLoc loc) {
  BodyState &state = *cx.state;
  Function &f = *cx.function();
  if (e == Bad)
    return Bad;
  if (e != NodeId::None && isOpen(cx, e) && u.hasErrors() && u.init.containsAuto(f.type.element()))
    u.classes.setResultType(f, cx.typeOf(e));
  if (e != NodeId::None && (isOpen(cx, e) || f.type.element()->is_dependent))
    return u.classes.statement(cx, NodeKind::Return, loc, e);
  if (!u.options.lang.isCXX()) {
    const QualType type = f.type.element();
    if (e == NodeId::None) {
      if (!type->isVoid() && !u.options.implicit_functions)
        return cx.fail(loc, "non-void function '" + std::string(f.name->name) + "' should return a value");
      return u.classes.statement(cx, NodeKind::Return, loc);
    }
    if (!type->isVoid())
      e = u.nodes.convert(cx, e, type, "returning from a function with result type");
    else if (!cx.typeOf(e)->isVoid())
      return cx.fail(loc, "void function '" + std::string(f.name->name) + "' should not return a value");
    e = u.exprs.withSizes(cx, e, 0);
    return e == Bad ? Bad : u.classes.statement(cx, NodeKind::Return, loc, e);
  }
  const Variable *v = e == NodeId::None ? nullptr : u.operators.movableVariable(cx, e);
  // C++23: the name of what can be moved is an xvalue, but decltype(auto) takes the type of a name without parentheses.
  const bool is_variable = v && cx.node(e).is(NodeKind::DeclRef), is_xvalue = v && u.since(LangOptions::CXX23);
  const NodeId named = e;
  if (is_xvalue)
    e = u.init.toXValue(cx, e, loc);
  if (u.init.containsAuto(state.result_pattern)) {
    const FunctionTree *const tree = static_cast<Fn &>(f).tree;
    const bool is_first = u.init.containsAuto(f.type.element());
    const TypeTree *const declared = is_first && tree && tree->type ? tree->type->element : nullptr;
    if (cx.is_discarded)
      return u.classes.statement(cx, NodeKind::Null, loc);
    QualType type = state.result_pattern;
    if (e == NodeId::None || cx.typeOf(e)->isVoid()) {
      if (!type->isAuto())
        return cx.fail(loc, "cannot deduce the return type from an omitted expression");
      type = u.types.voidType();
      if (!u.init.checkDeduced(cx, declared, type))
        return Bad;
    } else if (cx.node(e).is(NodeKind::BracedList)) {
      return cx.fail(loc, "cannot deduce return type from initializer list");
    } else {
      const bool is_name = type->kind == TypeKind::DecltypeAuto && !(cx.node(named).flags & Node::Paren);
      type = u.init.deduceAuto(cx, type, is_name ? named : e, loc, declared);
    }
    if (!type)
      return Bad;
    if (is_first)
      u.classes.setResultType(f, type);
    else if (!u.overloading.isSame(f.type.element(), type->isRecord() ? type : type.unqualified()))
      return cx.fail(loc, "'auto' in return type deduced as '" + u.print(type) + "' here but deduced as '" +
                              u.print(f.type.element()) + "' in earlier return statement");
  }
  const QualType type = f.type.element();
  if (!f.attrs.is_noreturn && type->isVoid() && e != NodeId::None && !cx.typeOf(e)->isVoid())
    return cx.fail(loc, f.function_kind == FunctionKind::Constructor
                            ? "constructor '" + std::string(f.parent->name->name) + "' should not return a value"
                        : f.function_kind == FunctionKind::Destructor
                            ? "destructor '~" + std::string(f.parent->name->name) + "' should not return a value"
                            : "void function '" + u.operators.nameOf(f) + "' should not return a value");
  if (e == NodeId::None) {
    if (!type->isVoid() && !type->is_dependent)
      return cx.fail(loc, "non-void function '" + u.operators.nameOf(f) + "' should return a value");
    return u.classes.statement(cx, NodeKind::Return, loc);
  }
  if (type->isVoid())
    return u.classes.statement(cx, NodeKind::Return, loc, u.init.fullExpression(cx, e));
  if (!type->isReference() && !u.nodes.requireComplete(cx, type, loc))
    return Bad;
  const bool is_result = v && !v->is_parameter && !v->type->isReference() && type->isRecord() && v->type->isRecord() &&
                         v->type->record == type->record && !v->attrs.align && is_variable;
  if (v && !is_xvalue && (type->isRecord() || type->kind == TypeKind::RValueReference || v->type->isRecord()))
    e = u.operators.moveIfPossible(cx, type, e, loc);
  if (e == Bad)
    return Bad;
  e = cx.node(e).is(NodeKind::BracedList) && type->isReference() ? u.init.bindReference(cx, type, e, loc)
                                                                 : u.init.convertCopy(cx, type, e, "returning", loc);
  if (e == Bad)
    return Bad;
  if (type->isReference() && u.since(LangOptions::CXX26) && u.init.refersToTemporary(cx, e))
    return cx.fail(loc, "returning reference to local temporary object");
  if (type->isRecord() && !u.classes.useDestructor(cx, *type->record, loc))
    return Bad;
  const NodeId s = u.classes.statement(cx, NodeKind::Return, loc, u.init.fullExpression(cx, e));
  if (s != Bad)
    state.returned.push_back({s, state.scope, is_result ? v : nullptr});
  return s;
}

//===----------------------------------------------------------------------===//
// Assembler
//===----------------------------------------------------------------------===//

bool Statements::asmOperands(const Cx &cx, std::span<const AsmOperandTree> trees, bool is_output,
                             std::vector<AsmOperand> &out) {
  for (const AsmOperandTree &t : trees) {
    NodeId e = u.exprs.check(cx, *t.value);
    if (e == Bad)
      return false;
    // An operand in memory is an object.
    const std::string_view c = t.constraint;
    const bool is_memory = c.find_first_of("rqQRabcdSDAxXgi0123456789[nIJKLMNOeZstuf") == c.npos;
    __int128 value;
    if (is_output) {
      // An array can be in memory.
      if (!Nodes::isOpen(cx, e) && !(cx.typeOf(e)->isArray() && cx.node(e).isLValue()) &&
          !u.nodes.checkAssignable(cx, e, cx.locOf(e)))
        return false;
    } else if (c.find_first_of("inIJKLMNOeZg") != c.npos && cx.typeOf(e)->isInteger() &&
               u.constants.constantInteger(cx, e, value)) {
      e = u.nodes.constant(cx, value, cx.typeOf(e), cx.locOf(e));
    } else if (!is_memory || !cx.node(e).isLValue()) {
      e = u.nodes.rvalue(cx, e);
    }
    if (e == Bad)
      return false;
    out.push_back({t.constraint, t.name, e});
  }
  return true;
}

NodeId Statements::asmStatement(const Cx &cx, const AsmStmtTree &a, SourceLoc loc) {
  std::vector<AsmOperand> outputs, inputs;
  if (!asmOperands(cx, a.outputs, true, outputs) || !asmOperands(cx, a.inputs, false, inputs))
    return Bad;
  for (Identifier *name : a.labels)
    labelNamed(cx, name, loc);
  AsmStatement s{};
  s.text = a.text;
  // Without outputs it is there for its effects.
  s.is_volatile = a.is_volatile || outputs.empty();
  s.is_goto = a.is_goto, s.is_basic = a.is_basic;
  s.outputs = u.arena.copy(std::span<const AsmOperand>(outputs));
  s.inputs = u.arena.copy(std::span<const AsmOperand>(inputs));
  s.clobbers = u.arena.copy(a.clobbers);
  return u.classes.statement(cx, NodeKind::Asm, loc, NodeId(cx.body().assembly.push(s)));
}

//===----------------------------------------------------------------------===//
// Declarations in blocks
//===----------------------------------------------------------------------===//

// The place of a local declaration in the innermost function, or null.
static Decl **slotOf(const Cx &cx, const Symbol *s) {
  if (!s || !s->is_local)
    return nullptr;
  for (const Env *env = cx.env; env; env = env->outer)
    if (env->kind == Env::OfFrame)
      return s->slot < env->frame->slots.size() ? &env->frame->slots[s->slot] : nullptr;
  return nullptr;
}

void Statements::setEntity(const Cx &cx, Symbol &s, Decl *d) {
  if (Decl **slot = slotOf(cx, &s))
    *slot = d;
  else
    s.entity = d;
}

// A type or function. Each element of an expansion has its own, but reading a declaration again gives the same.
Decl *Statements::declareLocal(const Cx &cx, DeclTree &t) {
  Decl **const slot = slotOf(cx, t.symbol);
  if (slot && *slot && cx.pack_index < 0)
    return *slot;
  Decl *d = u.decls.create(cx, t, cx.env, nullptr);
  if (d && slot)
    *slot = d;
  return d;
}

bool Statements::declarations(const Cx &cx, std::span<DeclTree *const> decls, SmallVector<NodeId> &out) {
  DeducedAuto first_auto;
  for (DeclTree *d : decls) {
    const SourceLoc loc = cx.loc(d->extent);
    switch (d->kind) {
    case DeclTreeKind::Variable: {
      auto &t = *as<VariableTree>(d);
      if (!t.name) {
        if (!anonymousUnion(cx, t, out))
          return false;
        break;
      }
      // One with an open type is not that of the instances.
      if (t.specifiers->storage == Storage::Extern && !Expressions::isDependent(cx, t.type->mask)) {
        if (t.style != InitStyle::None)
          return cx.failTo(loc, "declaration of block scope identifier with linkage cannot have an initializer");
        Decl *v = declareLocal(cx, t);
        if (!v || !u.decls.typed(static_cast<Var &>(*v)))
          return false;
        break;
      }
      Var *v = declareVariable(cx, t);
      if (!v)
        return u.setBroken(t.name), cx.state->is_cut = cx.is_instance && !(cx.env && cx.env->open), false;
      const QualType declared = v->type;
      if (!initializeVariable(cx, *v, t, NodeId::None, out))
        return false;
      if (!u.init.checkSameAuto(cx, first_auto, declared, t, v->type))
        return false;
      break;
    }
    case DeclTreeKind::Binding:
      if (!bind(cx, *as<BindingTree>(d), NodeId::None, &out))
        return false;
      break;
    case DeclTreeKind::Function: {
      cx.state->pending_sizes.clear();
      Decl *f = declareLocal(cx, *d);
      if (!f || !u.decls.typed(static_cast<Fn &>(*f)) || !u.decls.checkDefaultArguments(cx, static_cast<Fn &>(*f)))
        return false;
      break;
    }
    case DeclTreeKind::Class: {
      auto &t = *as<ClassTree>(d);
      if (t.is_elaborated)
        break;
      // The definition of a member of a local class: class A::B {};
      const bool is_member = t.symbol && t.symbol->scope && t.symbol->scope->kind == Scope::Class;
      auto *c = static_cast<Class *>(is_member ? u.lookup.entityOf(cx, *t.symbol) : declareLocal(cx, t));
      if (!c || (t.is_definition && !c->is_open && !u.decls.complete(*c)))
        return false;
      flushSizes(cx, out);
      break;
    }
    case DeclTreeKind::Enum: {
      auto &t = *as<EnumTree>(d);
      if (t.is_elaborated)
        break;
      auto *e = static_cast<EnumDecl *>(declareLocal(cx, t));
      if (!e || (t.is_definition && !u.decls.complete(*e)))
        return false;
      break;
    }
    case DeclTreeKind::Typedef: {
      auto &t = *as<TypedefTree>(d);
      auto *a = static_cast<Alias *>(declareLocal(cx, t));
      const QualType type = a ? u.type_trees.of(cx, *t.type) : QualType();
      if (!type)
        return false;
      flushSizes(cx, out);
      // The sizes are values of this body.
      if (!u.options.lang.isCXX()) {
        Attributes attrs;
        a->type = u.type_trees.withAttributes(cx, type, t.attributes, attrs), a->typed = State::Known;
        if (!a->type || !u.decls.checkTypedef(cx, *a))
          return false;
      } else if (isVariablyModified(type))
        a->type = type, a->typed = State::Known;
      else if (!u.decls.typed(*a))
        return false;
      break;
    }
    case DeclTreeKind::StaticAssert:
      if (!staticAssert(cx, *as<StaticAssertTree>(d)))
        return false;
      break;
    case DeclTreeKind::Using:
    case DeclTreeKind::UsingEnum:
    case DeclTreeKind::UsingDirective:
    case DeclTreeKind::NamespaceAlias:
      // Only names.
      break;
    default:
      return cx.unsupported(loc, "declaration in a block"), false;
    }
  }
  return true;
}

bool Statements::staticAssert(const Cx &cx, const StaticAssertTree &t) {
  if (Expressions::isDependent(cx, t.condition->mask))
    return true;
  const std::optional<bool> value = u.exprs.condition(cx, *t.condition, "static assertion expression");
  // One that fails in a template matters only in an instance.
  if (!value || *value || (cx.env && cx.env->open))
    return value.has_value();
  std::string message;
  if (t.message && !u.exprs.text(cx, *t.message, message))
    return false;
  return cx.failTo(cx.loc(t.extent), "static assertion failed" + (message.empty() ? "" : ": " + message));
}

Var *Statements::createInBlock(const Cx &cx, const Specifiers &spec, QualType type, Identifier *name, SourceLoc loc) {
  Var *v = u.init.createLocal(cx, type, name, loc);
  v->function = cx.function();
  v->storage = spec.storage;
  v->is_constexpr = spec.is_constexpr;
  if (spec.storage == Storage::Static || spec.is_thread) {
    v->is_local = false;
    v->tls = spec.is_thread ? TLSKind::GeneralDynamic : TLSKind::None;
    v->local_number = u.emission.nextLocalNumber(cx.function(), name);
    v->is_linkonce = cx.function() && cx.function()->is_linkonce;
  }
  return v;
}

// A variable of the block, with its type as it is declared. Null after an error.
Var *Statements::declareVariable(const Cx &cx, VariableTree &t) {
  const SourceLoc loc = cx.loc(t.extent);
  const Specifiers &spec = *t.specifiers;
  Attributes attrs;
  u.type_trees.attributesOf(cx, spec.attributes, attrs);
  u.type_trees.attributesOf(cx, t.attributes, attrs);
  Cx own = cx;
  if (spec.storage == Storage::Static || t.style != InitStyle::None)
    own.bounds = Bounds::Folded;
  QualType type = u.type_trees.of(own, *t.type);
  // The alignment is that of the variable, not of its type.
  if (type)
    type = u.type_trees.applyAttributes(cx, type, attrs, loc);
  if (!type || cx.failed() || !u.type_trees.checkAlignas(cx, attrs, type))
    return nullptr;
  if (spec.is_constexpr)
    type = u.types.qualified(type, QualType::Const);
  if (type->isVoid())
    return hasError(t.init) ? (cx.errors->silence(), nullptr)
                            : (cx.fail(loc, "variable has incomplete type 'void'"), nullptr);
  const bool is_static = spec.storage == Storage::Static || spec.is_thread;
  if (is_static && (u.options.lang.isCXX() ? isVariablyModified(type) : isVariable(type)))
    return cx.fail(loc, "variably modified type of a variable with linkage or static storage"), nullptr;
  Var *v = createInBlock(cx, spec, type, t.name, loc);
  v->tree = &t, v->env = cx.env;
  v->attrs.assign(attrs, u.arena);
  if (!u.type_trees.checkPlaces(cx, t.attributes, placeOf(*v)))
    return nullptr;
  if (!t.asm_name.empty())
    v->attrs.ownRare(u.arena).asm_name = t.asm_name;
  // Several "_" in a block have no name that is of use.
  const Symbol *before = t.symbol ? t.symbol->prev : nullptr;
  v->is_repeated = !is_static && before && before->kind == SymbolKind::Variable && t.name && t.name->name == "_";
  if (t.symbol)
    setEntity(cx, *t.symbol, v);
  return v;
}

bool Statements::initializeVariable(const Cx &cx, Var &v, const VariableTree &t, NodeId value,
                                    SmallVector<NodeId> &out) {
  BodyState &state = *cx.state;
  const SourceLoc loc = v.loc;
  if (v.is_local || !u.options.lang.isCXX())
    flushSizes(cx, out);
  auto is_open = [&](const ExprTree *e) { return Expressions::isDependent(cx, e->mask); };
  // Whatever T is, "T &x;" and "T x[];" are errors.
  const bool lacks_value = value == NodeId::None && t.style == InitStyle::None &&
                           t.specifiers->storage != Storage::Extern &&
                           (v.type->isReference() || (v.type->isArray() && v.type->is_unbounded));
  if (!lacks_value && (Expressions::isDependent(cx, t.type->mask) || std::ranges::any_of(t.init, is_open))) {
    if (u.init.containsAuto(v.type))
      v.type = u.types.get(TypeKind::Dependent);
    return true;
  }
  v.initialized = State::InProgress;
  const unsigned outer_temporaries = std::exchange(state.num_temporaries, 0);
  Cx inner = cx;
  inner.initialized_variable = &v;
  QualType type = v.type;
  const bool is_deduced = u.init.containsAuto(type) || type->kind == TypeKind::TemplateId;
  if (value == NodeId::None) {
    value = u.exprs.initializer(inner, type, t.style, t.init, loc, t.type);
  } else {
    if (u.init.containsAuto(type) &&
        !u.init.deduceInitialized(inner, type, {&value, 1}, false, InitKind::Copy, loc, t.type))
      value = Bad;
    value = value == Bad ? Bad : u.init.initialize(inner, type, value, InitKind::Copy, loc);
  }
  if (value != NodeId::None)
    value = u.init.fullExpression(inner, value);
  state.num_temporaries = outer_temporaries;
  v.initialized = value == Bad ? State::Failed : State::Known;
  if (value == Bad)
    return false;
  if (value != NodeId::None && isOpen(cx, value))
    return v.type = type, true;
  v.type = type;
  if (is_deduced && !u.type_trees.checkAlignas(cx, t, type))
    return false;
  if (!u.options.lang.isCXX()) {
    v.flexible_end = std::exchange(state.flexible_end, 0);
    if (!isVariable(type) && !u.nodes.requireComplete(cx, type, loc, "variable has incomplete type"))
      return false;
    if (v.is_local && v.flexible_end)
      return cx.failTo(loc, "initialization of a flexible array member of a local variable");
    if (!v.is_local && !v.is_constexpr && value != NodeId::None && !u.constants.foldStatic(cx, value))
      return false;
    if (!v.is_local || v.is_constexpr || type.isConst())
      v.init = value, v.body = &cx.body();
    if (v.is_constexpr && !u.constants.checkConstant(cx, v))
      return false;
    if (v.is_local)
      out.push_back(declareNode(cx, &v, v.is_constexpr ? v.init : value, loc));
    else
      v.is_defined = true;
    return true;
  }
  const QualType element = elementOf(type);
  if ((!isVariable(type) && !u.nodes.requireComplete(cx, type, loc, "variable has incomplete type")) ||
      (type->isRecord() && !u.classes.checkConcrete(cx, type, loc, "variable")) ||
      (element->isRecord() && !v.attrs.no_destroy &&
       !u.classes.useDestructor(cx, *element->record, loc, type->isArray() ? "temporary of type" : "variable of type")))
    return false;
  if (v.is_constexpr || Classes::isTopConst(type) || type->isReference() || !v.is_local) {
    v.init = value;
    v.body = &cx.body();
  }
  if (((v.is_constexpr || t.specifiers->is_constinit) && !u.constants.checkConstant(cx, v)) ||
      !u.emission.checkThread(cx, v, *t.specifiers))
    return false;
  if (v.is_local)
    out.push_back(declareNode(cx, &v, v.is_constexpr ? v.init : value, loc));
  else
    u.emission.defineStatic(cx, v, loc, &out);
  return true;
}

NodeId Statements::declareNode(const Cx &cx, Variable *v, NodeId init, SourceLoc loc) {
  const NodeId n = u.classes.statement(cx, NodeKind::Declare, loc, init);
  if (n == Bad)
    return Bad;
  cx.node(n).decl = v;
  if (isVariable(v->type)) {
    const NodeId size = u.nodes.sizeOfNode(cx, v->type, loc);
    cx.node(n).b = size;
  }
  if (isVariable(v->type) || (u.options.lang.isCXX() && (init != NodeId::None || u.init.needsDestructor(v->type))))
    protect(*cx.state);
  return n;
}

// Variables of a template whose types are only known in an instance.
void Statements::setOpen(const Cx &cx, std::span<Symbol *const> names, SourceLoc loc) {
  for (Symbol *s : names)
    setEntity(cx, *s, u.init.createLocal(cx, u.types.get(TypeKind::Dependent), s->name, loc));
}

// union { int a; char b; }; in a block: a variable without a name, and one for each member that stands for that part.
bool Statements::anonymousUnion(const Cx &cx, VariableTree &t, SmallVector<NodeId> &out) {
  const SourceLoc loc = cx.loc(t.extent);
  const QualType type = u.type_trees.of(cx, *t.type);
  if (type && type->isRecord() && static_cast<Class *>(type->record)->is_open) {
    setOpen(cx, t.anonymous_members, loc);
    return true;
  }
  if (!type || !u.nodes.requireComplete(cx, type, loc))
    return false;
  if (!type->isRecord() || !type->record->is_union)
    return cx.failTo(loc, "anonymous structs and classes must be class members");
  if (t.anonymous_members.empty())
    return true;
  Var *v = createInBlock(cx, *t.specifiers, type.unqualified(), t.anonymous_members[0]->name, loc);
  if (!initializeVariable(cx, *v, t, NodeId::None, out))
    return false;
  // A constant one needs no initializer.
  v->type = type;
  for (Symbol *s : t.anonymous_members) {
    const NodeId part = u.nodes.member(cx, u.nodes.reference(cx, v, loc), s->name, false, loc);
    if (part == Bad)
      return false;
    Var *alias = u.create<Var>(DeclKind::Variable, loc, s->name, cx.typeOf(part));
    alias->typed = alias->initialized = State::Known;
    alias->is_local = true;
    alias->function = cx.function();
    alias->alias = part;
    alias->body = &cx.body();
    setEntity(cx, *s, alias);
  }
  return true;
}

//===----------------------------------------------------------------------===//
// Structured bindings
//===----------------------------------------------------------------------===//

// The object that is bound, or the reference to an element of a tuple.
Var *Statements::createBinding(const Cx &cx, const BindingTree &t, QualType type, Identifier *name, SourceLoc loc,
                               bool is_block, DeclScope *scope) {
  const Specifiers &spec = *t.specifiers;
  if (is_block && spec.storage != Storage::Static && !spec.is_thread) {
    Var *v = u.init.createLocal(cx, type, name, loc);
    v->function = cx.function();
    return v;
  }
  Var *v = u.create<Var>(DeclKind::Variable, loc, name, type);
  v->typed = v->initialized = State::Known;
  v->storage = spec.storage;
  v->tls = spec.is_thread ? TLSKind::GeneralDynamic : TLSKind::None;
  if (is_block) {
    v->function = cx.function();
    v->local_number = u.emission.nextLocalNumber(cx.function(), name);
    v->is_linkonce = cx.function()->is_linkonce;
    return v;
  }
  const bool is_const = !type->isReference() && Classes::isTopConst(type) && !type.isVolatile();
  const bool is_internal = spec.storage == Storage::Static || Classes::isInternalScope(scope) ||
                           (is_const && spec.storage != Storage::Extern && !spec.is_inline);
  v->linkage = is_internal ? Linkage::Internal : Linkage::External;
  v->attrs.visibility = is_internal ? 0 : t.visibility;
  v->scope = scope;
  u.emission.setThread(*v, spec);
  return v;
}

// Declares or defines what createBinding made.
bool Statements::initializeBinding(const Cx &cx, Var &v, NodeId value, SmallVector<NodeId> *out) {
  if (value == Bad)
    return false;
  v.init = value, v.body = &cx.body();
  if (v.is_local) {
    out->push_back(declareNode(cx, &v, value, v.loc));
    return true;
  }
  u.emission.defineStatic(cx, v, v.loc, out);
  return true;
}

bool Statements::bind(const Cx &cx, const BindingTree &t, NodeId value, SmallVector<NodeId> *out, DeclScope *scope) {
  const SourceLoc loc = cx.loc(t.extent);
  const QualType declared = u.type_trees.of(cx, *t.type);
  if (!declared)
    return false;
  std::string name = "DC";
  for (const Symbol *s : t.names)
    name += std::to_string(s->name->name.size()) + std::string(s->name->name);
  Var *object = createBinding(cx, t, declared, u.lookup.special(name + "E"), loc, out, scope);
  object->is_binding = true;
  object->env = cx.env;
  Cx inner = cx;
  inner.initialized_variable = object;
  bool is_direct = false;
  if (value == NodeId::None) {
    // auto [a, b](x) and {x}, too.
    is_direct = t.style == InitStyle::Direct || t.style == InitStyle::List;
    if (t.init.size() != 1)
      return cx.failTo(loc, "decomposition declaration requires one initializer");
    const ExprTree *e = t.init[0];
    if (t.style == InitStyle::List && e->kind == ExprKind::BracedList && e->list.size() == 1)
      e = e->list[0];
    value = u.operators.resolveName(cx, u.exprs.check(inner, *e));
  }
  if (value == Bad)
    return false;
  if (isOpen(cx, value) || declared->is_dependent) {
    setOpen(cx, t.names, loc);
    return true;
  }
  QualType type = declared;
  if (type->isAuto() && cx.typeOf(value)->isArray()) {
    // An array is copied, element by element.
    type = u.types.qualified(cx.typeOf(value), type.quals());
    value = u.classes.copyOfPart(inner, u.types.unqualified(type), value, cx.node(value).isXValue(), loc, is_direct);
  } else {
    if (!u.init.deduceInitialized(inner, type, {&value, 1}, cx.node(value).is(NodeKind::BracedList), InitKind::Copy,
                                  loc))
      return false;
    value = u.init.initialize(inner, type, value, InitKind::Copy, loc);
  }
  if (value != NodeId::None)
    value = u.init.fullExpression(inner, value);
  if (value == Bad)
    return false;
  object->type = type;
  return initializeBinding(cx, *object, value, out) && bindParts(cx, t, *object, out, scope);
}

// Not unnamed bit-fields.
static bool hasOwnMembers(const Record &r) {
  return std::ranges::any_of(r.fields, [](const Field *f) { return f->name || f->is_anonymous; });
}
static bool hasMembers(const Record &r) {
  return hasOwnMembers(r) || std::ranges::any_of(r.bases, [](const BaseClass &b) { return hasMembers(*b.record); });
}

bool Statements::bindParts(const Cx &cx, const BindingTree &t, Var &object, SmallVector<NodeId> *out,
                           DeclScope *scope) {
  const SourceLoc loc = object.loc;
  const QualType type = object.type->isReference() ? object.type.element() : object.type;
  auto declare = [&](Symbol &s, Var *v) {
    v->is_repeated = out && s.name->name == "_" && s.prev && s.prev->kind == SymbolKind::Variable;
    setEntity(cx, s, v);
  };
  auto bind_part = [&](size_t i, NodeId alias) {
    if (alias == Bad)
      return false;
    Var *v = u.init.createLocal(cx, cx.typeOf(alias), t.names[i]->name, loc);
    v->function = object.is_local ? cx.function() : nullptr;
    v->alias = alias;
    v->is_binding = true;
    v->body = &cx.body();
    declare(*t.names[i], v);
    return true;
  };
  auto check_count = [&](uint64_t count) {
    return count == t.names.size() ||
           cx.failTo(loc, "type '" + u.print(type) + "' decomposes into " + std::to_string(count) + " elements, but " +
                              std::to_string(t.names.size()) + " names were provided");
  };
  if (type->isArray()) {
    if (!check_count(type->count))
      return false;
    for (size_t i = 0; i != t.names.size(); ++i) {
      const NodeId array = u.operators.nameVariable(cx, object, loc);
      if (!bind_part(i, u.nodes.subscript(cx, array, u.nodes.constant(cx, i, u.types.sizeType(), loc), loc)))
        return false;
    }
    return true;
  }
  if (!type->isRecord())
    return cx.failTo(loc, "cannot bind non-class, non-array type '" + u.print(type) + "'");
  if (!u.nodes.requireComplete(cx, type, loc))
    return false;
  const std::optional<int64_t> tuple_size = u.deduction.tupleSize(cx, type, loc);
  if (!tuple_size)
    return false;
  if (*tuple_size >= 0) {
    if (!check_count(*tuple_size))
      return false;
    for (size_t i = 0; i != t.names.size(); ++i) {
      QualType element;
      NodeId init = u.deduction.tupleElement(cx, object, i, element, loc);
      if (init == Bad)
        return false;
      const Node n = cx.node(init);
      Var *v = createBinding(cx, t, u.types.referenceTo(element, !n.isLValue() || n.isXValue()), t.names[i]->name, loc,
                             out, scope);
      v->tuple_element = element;
      init = u.init.bindReference(cx, v->type, init, loc);
      if (init == Bad)
        return false;
      u.init.extendTemporaries(cx, init, false);
      if (!initializeBinding(cx, *v, u.init.fullExpression(cx, init), out))
        return false;
      declare(*t.names[i], v);
    }
    return true;
  }
  // All members are in the class or in one base.
  const Record *owner = type->record;
  for (const Record *next = owner; next;) {
    owner = std::exchange(next, nullptr);
    if (!hasOwnMembers(*owner))
      for (const BaseClass &b : owner->bases)
        if (hasMembers(*b.record))
          next = b.record;
  }
  std::vector<const Field *> fields;
  for (const Field *f : owner->fields)
    if (f->name)
      fields.push_back(f);
  if (!check_count(fields.size()))
    return false;
  for (size_t i = 0; i != fields.size(); ++i) {
    const NodeId base = u.overloading.toBase(cx, u.operators.nameVariable(cx, object, loc), *owner, loc);
    if (base == Bad || !u.operators.checkAccess(cx, *fields[i], loc) ||
        !bind_part(i, u.operators.memberOf(cx, base, *fields[i], loc)))
      return false;
  }
  return true;
}
} // namespace lamvil::front
