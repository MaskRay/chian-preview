//===- Expressions.cpp - From trees to nodes ------------------------------===//
#include "Front/Unit.h"

namespace lamvil::front {
SourceLoc Cx::locOfType(const TypeTree &t) const {
  const TypeTree *type = &t;
  while (type->element)
    type = type->element;
  const NameTree *const constraint = type->kind == TypeTreeKind::Auto ? type->name : nullptr;
  const Token *p = base + (constraint ? constraint->extent : type->extent).first;
  while (p->is(Tok::Const) || p->is(Tok::Volatile))
    ++p;
  return p->loc;
}

NodeId Expressions::check(const Cx &cx, const ExprTree &e) {
  const SourceLoc loc = cx.loc(e.extent);
  if (isDependent(cx, e.mask))
    return u.nodes.open(cx, loc);
  if (cx.is_address_operand && e.kind != ExprKind::Name) {
    Cx inner = cx;
    inner.is_address_operand = false;
    return check(inner, e);
  }
  if (!u.options.lang.isCXX())
    if (const NodeId n = checkInC(cx, e, loc); n != NodeId::None)
      return n;
  switch (e.kind) {
  case ExprKind::Invalid:
    return u.nodes.open(cx, loc);
  case ExprKind::Number:
    return number(cx, e, loc);
  case ExprKind::Character:
    return character(cx, e, loc);
  case ExprKind::String:
    return string(cx, e, loc);
  case ExprKind::Bool:
    return u.nodes.constant(cx, e.is_true, u.types.get(TypeKind::Bool), loc);
  case ExprKind::Nullptr:
    return u.nodes.constant(cx, 0, u.types.get(TypeKind::NullPtr), loc);
  case ExprKind::This:
    return u.classes.thisPointer(cx, loc);
  case ExprKind::FunctionName:
    return functionName(cx, e.op, loc);
  case ExprKind::Name:
    return u.operators.name(cx, *e.name, loc);
  case ExprKind::Paren: {
    const NodeId a = check(cx, *e.a);
    if (a == Bad)
      return Bad;
    Node &n = cx.node(a);
    n.flags |= Node::Paren;
    // (&C::f) is a pointer to a member, &(C::f) is not.
    if (n.is(NodeKind::OverloadSet) && !(n.extra & AddressTaken))
      n.extra |= Parenthesized;
    return a;
  }
  case ExprKind::Unary: {
    if (e.op == Tok::Extension)
      return check(cx, *e.a);
    if (e.op == Tok::PlusPlus || e.op == Tok::MinusMinus)
      return u.operators.updateCXX(cx.withOperators(e.name), e.op, check(cx, *e.a), loc, /*is_postfix=*/false);
    if (e.op != Tok::Amp || e.a->kind != ExprKind::Name)
      return u.operators.unaryCXX(cx.withOperators(e.name), e.op, check(cx, *e.a), loc);
    Cx inner = cx;
    inner.is_address_operand = true;
    return u.operators.unaryCXX(cx, e.op, check(inner, *e.a), loc);
  }
  case ExprKind::Postfix:
    return u.operators.updateCXX(cx.withOperators(e.name), e.op, check(cx, *e.a), loc, /*is_postfix=*/true);
  case ExprKind::Binary:
    return binary(cx, e);
  case ExprKind::Conditional: {
    const NodeId c = check(cx, *e.a);
    if (c == Bad)
      return Bad;
    if (!e.b)
      return u.operators.conditionalOrObject(cx, c, check(cx, *e.c), loc);
    const NodeId a = check(cx, *e.b);
    return a == Bad ? Bad : u.operators.conditionalCXX(cx, c, a, check(cx, *e.c), loc);
  }
  case ExprKind::Call: {
    // A destructor is called by its name alone.
    if (e.a->kind == ExprKind::Member && e.a->name->function_kind == FunctionKind::Destructor)
      return e.list.empty() ? check(cx, *e.a) : cx.fail(loc, "destructor call has arguments");
    const NodeId callee = check(cx, *e.a);
    SmallVector<NodeId> args;
    if (callee == Bad || !checkList(cx, e.list, args))
      return Bad;
    const SourceLoc callee_loc = cx.locOf(callee);
    if (cx.decltype_call != &e)
      return u.operators.callCXX(cx, callee, args, callee_loc ? callee_loc : loc);
    Cx own = cx;
    own.decltype_call = nullptr, own.is_decltype_call = true;
    return u.operators.callCXX(own, callee, args, callee_loc ? callee_loc : loc);
  }
  case ExprKind::Subscript: {
    const NodeId a = check(cx, *e.a);
    SmallVector<NodeId> index;
    if (a == Bad || !checkList(cx, e.list, index))
      return Bad;
    return u.operators.subscriptCXX(cx, a, index, loc);
  }
  case ExprKind::Member:
    return u.operators.memberCXX(cx, check(cx, *e.a), e.op == Tok::Arrow, *e.name, loc);
  case ExprKind::Cast: {
    const QualType type = u.type_trees.of(cx, *e.type);
    return type ? Operators::noLiteral(cx, u.operators.castCXX(cx, check(cx, *e.a), type, loc)) : Bad;
  }
  case ExprKind::NamedCast: {
    const QualType type = u.type_trees.of(cx, *e.type);
    return type ? Operators::noLiteral(cx, u.operators.namedCast(cx, e.op, check(cx, *e.a), type, loc)) : Bad;
  }
  case ExprKind::Construct:
  case ExprKind::CompoundLiteral: {
    const bool is_literal = e.kind == ExprKind::CompoundLiteral;
    const QualType type = u.type_trees.of(cx, *e.type);
    SmallVector<NodeId> args;
    if (!type || !checkList(cx, is_literal ? ShortSpan<ExprTree *const>(&e.a, 1) : e.list, args))
      return Bad;
    const NodeId value =
        Operators::noLiteral(cx, u.operators.construction(cx, type, args, is_literal || e.is_list, loc));
    return is_literal ? u.init.literalObject(cx, type, value, loc) : value;
  }
  case ExprKind::BracedList: {
    SmallVector<NodeId> items;
    return checkList(cx, e.list, items) ? u.init.bracedList(cx, items, loc) : Bad;
  }
  case ExprKind::Designated: {
    const NodeId value = check(cx, *e.a);
    if (e.word || value == Bad)
      return u.init.designator(cx, e.word, value, loc);
    __int128 first = 0, last = 0;
    if (!constant(cx, *e.b, first, "an array designator") || (e.c && !constant(cx, *e.c, last, "an array designator")))
      return Bad;
    if (!e.c)
      last = first;
    if (first < 0 || last < first || last > INT32_MAX)
      return cx.fail(loc, "array designator index is out of bounds");
    return u.init.designator(cx, first, last, value, loc);
  }
  case ExprKind::Query:
    return query(cx, e, loc);
  case ExprKind::PackSize: {
    Templates::PackShape shape;
    if (!u.templates.shapeOf(cx, patternOf(*e.name), shape, loc))
      return Bad;
    return u.nodes.constant(cx, shape.expansions.size(), u.types.sizeType(), loc);
  }
  case ExprKind::PackElement: {
    Cx element = cx;
    return enterElement(element, *e.a->name, *e.b, loc) ? check(element, *e.a) : Bad;
  }
  case ExprKind::New:
    return allocation(cx, *e.allocation, loc);
  case ExprKind::Delete:
    return u.operators.deleteObject(cx, check(cx, *e.a), e.is_array, e.is_global, loc);
  case ExprKind::Throw:
    return u.operators.throwValue(cx, e.a ? check(cx, *e.a) : NodeId::None, loc);
  case ExprKind::Lambda:
    return u.lambdas.check(cx, *e.lambda, loc);
  case ExprKind::Fold:
    return fold(cx, e, loc);
  case ExprKind::Expansion:
    return cx.fail(loc, "pack expansion is not allowed here");
  case ExprKind::Requires:
    return u.templates.requires_(cx, *e.requirements, loc);
  case ExprKind::Statement:
    return u.stmts.statementExpression(cx, *e.block, loc);
  case ExprKind::Trait:
    return trait(cx, e, loc);
  case ExprKind::Offsetof:
    return offsetOf(cx, e, loc);
  case ExprKind::Object:
    return cx.offsetof_object;
  case ExprKind::VAArg:
    return argumentOfVAList(cx, e, loc);
  case ExprKind::TypesCompatible: {
    QualType a = u.type_trees.of(cx, *e.types[0].type), b = a ? u.type_trees.of(cx, *e.types[1].type) : a;
    if (!b)
      return Bad;
    a = u.types.unqualified(a), b = u.types.unqualified(b);
    // Different enumerations are different, and so is their underlying type.
    return u.nodes.constant(cx, a->isEnum() == b->isEnum() && u.types.areCompatible(a, b), u.types.intType(), loc);
  }
  case ExprKind::BuiltinCast:
    return builtinCast(cx, e, loc);
  case ExprKind::Generic:
    return generic(cx, e, loc);
  case ExprKind::Choose: {
    const NodeId a = check(cx.unevaluated(), *e.a);
    __int128 value = 0;
    if (!u.options.lang.isCXX() && a != Bad) {
      if (!constant(cx, *e.a, value, "the first argument of __builtin_choose_expr"))
        return Bad;
    } else if (a == Bad || !u.constants.constantInteger(cx, u.nodes.rvalue(cx, a), value))
      return cx.failed()
                 ? Bad
                 : cx.fail(loc, "the first argument of __builtin_choose_expr is no integer constant expression");
    return check(cx, value ? *e.b : *e.c);
  }
  case ExprKind::LabelAddress:
    return u.stmts.labelAddress(cx, e.word, loc);
  }
  return cx.unsupported(loc, "expression");
}

NodeId Expressions::full(const Cx &cx, const ExprTree &e) { return u.init.fullExpression(cx, check(cx, e)); }

bool Expressions::checkList(const Cx &cx, std::span<ExprTree *const> list, SmallVector<NodeId> &out) {
  auto add = [&](const Cx &c, const ExprTree &e) {
    out.push_back(check(c, e));
    return out.back() != Bad;
  };
  bool is_valid = true;
  out.reserve(out.size() + list.size());
  for (const ExprTree *e : list) {
    if (e->kind == ExprKind::Expansion ? expand(cx, *e->a, [&](const Cx &c) { return add(c, *e->a); }) : add(cx, *e))
      continue;
    // The next one can have an error of its own.
    is_valid = false;
    if (!cx.errors->goOn())
      return false;
  }
  if (!is_valid)
    cx.errors->silence();
  return is_valid;
}

//===----------------------------------------------------------------------===//
// Operators
//===----------------------------------------------------------------------===//

NodeId Expressions::combine(const Cx &cx, Tok op, NodeId a, NodeId b, SourceLoc loc) {
  if (!u.options.lang.isCXX())
    return combineInC(cx, op, a, b, loc);
  if (op == Tok::Comma)
    return u.operators.commaCXX(cx, a, b, loc);
  if (op == Tok::Equal)
    return u.operators.assignCXX(cx, a, b, loc);
  if (assignmentOperator(op) != NodeKind::Null)
    return u.operators.compoundAssignCXX(cx, op, a, b, loc);
  return u.operators.binaryOperator(cx, op, a, b, loc);
}

// A long chain a + b + c + ... leans to the left: that needs no recursion.
NodeId Expressions::binary(const Cx &cx, const ExprTree &e) {
  SmallVector<const ExprTree *> chain{&e};
  while (chain.back()->a->kind == ExprKind::Binary)
    chain.push_back(chain.back()->a);
  NodeId left = check(cx, *chain.back()->a);
  for (size_t i = chain.size(); i-- && left != Bad;) {
    const NodeId right = check(cx, *chain[i]->b);
    if (right == Bad)
      return Bad;
    left = combine(chain[i]->name ? cx.withOperators(chain[i]->name) : cx, chain[i]->op, left, right,
                   cx.loc(chain[i]->extent));
  }
  return left;
}

NodeId Expressions::fold(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  NodeId result = NodeId::None;
  if (e.b && (result = check(cx, *e.b)) == Bad)
    return Bad;
  // (x1 op (x2 op init)): the last element is the first one, also for the numbers of lambdas.
  const bool is_valid = expand(
      cx, *e.a,
      [&](const Cx &c) {
        const NodeId value = check(c, *e.a);
        result = value == Bad || result == NodeId::None ? value
                 : e.is_left                            ? combine(cx, e.op, result, value, loc)
                                                        : combine(cx, e.op, value, result, loc);
        return result != Bad;
      },
      /*from_last=*/!e.is_left);
  if (!is_valid)
    return Bad;
  if (result != NodeId::None)
    return result;
  if (e.op == Tok::AmpAmp || e.op == Tok::PipePipe)
    return u.nodes.constant(cx, e.op == Tok::AmpAmp, u.types.get(TypeKind::Bool), loc);
  if (e.op == Tok::Comma)
    return u.nodes.toVoid(cx, u.nodes.constant(cx, 0, u.types.intType(), loc));
  return cx.fail(loc, "unary fold expression has empty expansion for an operator with no fallback value");
}

QualType Expressions::evaluateOperand(const Cx &cx, const ExprTree &e, NodeId n, const BodyState::Mark &start) {
  BodyState &state = *cx.state;
  if (state.pending_sizes.size() == start.num_sizes && isPure(cx.body(), n))
    return cx.typeOf(n);
  state.pending_sizes.resize(start.num_sizes);
  state.labels.resize(start.num_labels), state.jumps.resize(start.num_jumps);
  const NodeId value = u.operators.resolveName(cx, check(cx, e));
  if (value == Bad)
    return {};
  if (!isPure(cx.body(), value))
    state.pending_sizes.push_back(u.nodes.toVoid(cx, value));
  return cx.typeOf(value);
}

// sizeof, alignof, typeid, noexcept.
NodeId Expressions::query(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  if (e.op == Tok::Typeid)
    return u.operators.typeidOf(cx, e.type, e.a, loc);
  if (e.op == Tok::Noexcept)
    return u.operators.noexceptOf(cx, *e.a, loc);
  const bool is_alignof = e.op == Tok::Alignof;
  SmallVector<NodeId> &sizes = cx.state->pending_sizes;
  const size_t first_size = sizes.size();
  std::optional<UnevaluatedOperand> operand(std::in_place, u.operators, cx);
  const Cx &inner = operand->cx;
  QualType type;
  uint32_t align = 0;
  if (e.type) {
    Cx own = is_alignof ? inner : cx;
    // C: the bounds of an array do not matter to alignof, also where no function computes them.
    if (is_alignof && !u.options.lang.isCXX() && !cx.function())
      own.bounds = Bounds::OfParameter;
    type = u.type_trees.of(own, *e.type);
    if (!type)
      return Bad;
    operand.reset();
  } else {
    const BodyState::Mark start = cx.state->mark();
    const NodeId a = u.operators.resolveName(inner, check(inner, *e.a));
    if (a == Bad || !u.operators.checkTemporaries(inner, operand->first_node))
      return Bad;
    const Node n = cx.node(a);
    type = n.type;
    if (n.is(NodeKind::Member)) {
      const auto *f = static_cast<const Field *>(n.decl);
      if (f->is_bit_field)
        return cx.fail(loc, "invalid application of 'sizeof' to bit-field");
      align = f->align;
    } else if (n.is(NodeKind::DeclRef) && n.decl->kind != DeclKind::EnumConstant) {
      align = static_cast<const Entity *>(n.decl)->attrs.align;
    }
    operand.reset();
    if (!is_alignof && isVariable(type) && !(type = evaluateOperand(cx, *e.a, a, start)))
      return Bad;
  }
  if (!isVariable(type))
    sizes.resize(first_size);
  if (type->isReference())
    type = type.element();
  // GNU C counts bytes. In C++ it makes a template not viable.
  const bool is_counted = !u.options.lang.isCXX() && (type->isVoid() || type->isFunction());
  if (!is_counted && (type->isVoid() || type->isFunction()))
    return cx.fail(loc, type->isVoid() ? "invalid application of 'sizeof' to an incomplete type 'void'"
                                       : "invalid application of 'sizeof' to a function type");
  if (!is_alignof) {
    if (!is_counted && !isVariable(type) &&
        !u.nodes.requireComplete(cx, type, loc, "invalid application of 'sizeof' to an incomplete type"))
      return Bad;
    NodeId size = u.nodes.sizeOfNode(cx, type, loc);
    for (size_t i = sizes.size(); i-- != first_size && size != Bad;)
      size = u.nodes.add(cx, NodeKind::Comma, cx.typeOf(size), cx.locOf(size), sizes[i], size);
    sizes.resize(first_size);
    return size;
  }
  sizes.resize(first_size);
  if (is_counted)
    return u.nodes.constant(cx, std::max<uint32_t>(align, type->isFunction() ? 4 : alignOf(type)), u.types.sizeType(),
                            loc);
  if (!u.nodes.requireComplete(cx, elementOf(type), loc, "invalid application of 'alignof' to an incomplete type"))
    return Bad;
  return u.nodes.constant(cx, std::max(align, alignOf(type)), u.types.sizeType(), loc);
}

NodeId Expressions::allocation(const Cx &cx, const Allocation &a, SourceLoc loc) {
  SmallVector<NodeId> placement, init;
  Allocated result;
  if (!checkList(cx, a.placement, placement) || !(result.type = u.type_trees.of(cx, *a.type)))
    return Bad;
  if (a.count && (result.count = check(cx, *a.count)) == Bad)
    return Bad;
  Cx inner = cx;
  inner.initialized_variable = nullptr;
  if (!checkList(inner, a.init, init))
    return Bad;
  result.is_global = a.is_global, result.is_array = a.is_array;
  result.has_init = a.has_init, result.is_list = a.is_list;
  result.placement = placement, result.init = init;
  return u.operators.allocate(cx, result, loc);
}

NodeId Expressions::trait(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  std::vector<QualType> types;
  const ExprTree *index = nullptr;
  for (const ArgTree &a : e.types) {
    if (a.value) {
      index = a.value;
      continue;
    }
    auto add = [&](const Cx &c) {
      types.push_back(u.type_trees.of(c, *a.type));
      return bool(types.back());
    };
    if (!(a.is_expansion ? expand(cx, *a.type, add) : add(cx)))
      return Bad;
  }
  return u.traits.check(cx, e.trait, types, index, loc);
}

NodeId Expressions::generic(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  QualType type;
  if (e.a) {
    const NodeId a = u.nodes.rvalue(cx, check(cx, *e.a));
    if (a == Bad)
      return Bad;
    type = cx.typeOf(a).unqualified();
  } else if (!(type = u.type_trees.of(cx, *e.type))) {
    return Bad;
  }
  NodeId result = NodeId::None, other = NodeId::None;
  for (const GenericChoice &choice : e.choices) {
    const QualType candidate = choice.type ? u.type_trees.of(cx, *choice.type) : QualType();
    const NodeId value = choice.type && !candidate ? Bad : check(cx, *choice.value);
    if (value == Bad)
      return Bad;
    if (!choice.type) {
      other = value;
    } else if (u.types.composite(candidate, type)) {
      if (result != NodeId::None)
        return cx.fail(loc, "two associations of _Generic have compatible types");
      result = value;
    }
  }
  result = result == NodeId::None ? other : result;
  return result != NodeId::None
             ? result
             : cx.fail(loc, "no association of _Generic is compatible with type '" + u.print(type) + "'");
}

//===----------------------------------------------------------------------===//
// Constants, types, initializers
//===----------------------------------------------------------------------===//

bool Expressions::constant(const Cx &cx, const ExprTree &e, __int128 &value, const char *what) {
  const NodeId whole = check(cx, e);
  if (whole != Bad && u.nodes.isOpen(cx, whole))
    return cx.errors->silence(), false;
  if (!u.options.lang.isCXX()) {
    const NodeId n = u.nodes.rvalue(cx, whole);
    ConstantValue v;
    if (n == Bad)
      return false;
    if (!cx.typeOf(n)->isInteger() || !u.constants.foldInteger(cx, n, v))
      return cx.failTo(cx.loc(e.extent), std::string(what) + " is not an integer constant expression");
    return value = v.bits, true;
  }
  const NodeId n = u.operators.contextualInteger(cx, whole);
  if (n == Bad)
    return false;
  if (cx.typeOf(n)->isFloat())
    return cx.failTo(cx.loc(e.extent), "integral constant expression must have integral or unscoped enumeration type, "
                                       "not '" +
                                           u.print(cx.typeOf(n)) + "'");
  return u.constants.constantInteger(cx, n, value) ||
         u.constants.failTo(cx, cx.loc(e.extent), std::string(what) + " is not a constant expression");
}

std::optional<bool> Expressions::condition(const Cx &cx, const ExprTree &e, const char *what) {
  if (!u.options.lang.isCXX()) {
    __int128 value = 0;
    return constant(cx, e, value, "the condition of a static assertion") ? std::optional(value != 0) : std::nullopt;
  }
  const unsigned outer_temporaries = std::exchange(cx.state->num_temporaries, 0);
  const NodeId whole = u.operators.resolveName(cx, check(cx, e));
  if (whole != Bad && u.nodes.isOpen(cx, whole))
    return cx.errors->silence(), std::nullopt;
  const NodeId n = u.init.contextualBool(cx, whole);
  cx.state->num_temporaries = outer_temporaries;
  if (n == Bad)
    return std::nullopt;
  __int128 value = 0;
  if (!u.constants.constantInteger(cx, n, value)) {
    u.constants.failTo(cx, cx.loc(e.extent),
                       std::string(what) + " is not an integral constant expression" + u.constants.evaluationNote());
    return std::nullopt;
  }
  return value != 0;
}

bool Expressions::enterElement(Cx &cx, const NameTree &pack, const ExprTree &index, SourceLoc loc) {
  Templates::PackShape shape;
  __int128 value = 0;
  if (!u.templates.shapeOf(cx, patternOf(pack), shape, loc) || !constant(cx, index, value, "the index of a pack"))
    return false;
  const size_t size = shape.expansions.size();
  if (value < 0 || value >= size)
    return cx.failTo(loc, "invalid index " + std::to_string(int64_t(value)) + " for pack '" +
                              std::string(pack.id->name) + "' of size " + std::to_string(size));
  cx = cx.withPack(int32_t(value));
  return true;
}

QualType Expressions::typeOf(const Cx &cx, const ExprTree &e, bool as_decltype) {
  if (isDependent(cx, e.mask))
    return u.types.get(TypeKind::Dependent);
  if (e.kind == ExprKind::PackElement) {
    Cx element = cx;
    return enterElement(element, *e.a->name, *e.b, cx.loc(e.extent)) ? typeOf(element, *e.a, as_decltype) : QualType();
  }
  // The parameter of a template can stand for a constant object.
  if (const Symbol *s = as_decltype && e.kind == ExprKind::Name && !e.name->isQualified() ? e.name->symbol : nullptr;
      s && s->kind == SymbolKind::ValueParam)
    if (TemplateArg a; u.templates.argOfParam(cx, *s, a) && a.type)
      return a.type;
  if (!as_decltype) {
    const BodyState::Mark start = cx.state->mark();
    NodeId n;
    {
      const UnevaluatedOperand operand(u.operators, cx);
      n = u.operators.resolveName(operand.cx, check(operand.cx, e));
    }
    if (n == Bad)
      return {};
    if (const QualType type = cx.typeOf(n); isVariablyModified(type) && cx.function())
      return evaluateOperand(cx, e, n, start);
    cx.state->pending_sizes.resize(start.num_sizes);
    return cx.typeOf(n);
  }
  const ExprTree *call = &e;
  bool has_comma = false;
  while (call->kind == ExprKind::Paren || (call->kind == ExprKind::Binary && call->op == Tok::Comma)) {
    has_comma |= call->kind == ExprKind::Binary;
    call = call->kind == ExprKind::Paren ? call->a : call->b;
  }
  Cx outer = cx;
  outer.decltype_call = call->kind == ExprKind::Call ? call : nullptr;
  // An operator can be a call, too.
  outer.is_decltype_call = (has_comma && !outer.decltype_call) || call->kind == ExprKind::Unary ||
                           call->kind == ExprKind::Postfix || call->kind == ExprKind::Binary ||
                           call->kind == ExprKind::Subscript;
  const UnevaluatedOperand operand(u.operators, outer);
  const NodeId n = check(operand.cx, e);
  if (n == Bad)
    return {};
  const QualType type = u.init.decltypeOf(operand.cx, n);
  if (!type || !u.operators.checkTemporaries(operand.cx, operand.first_node, n))
    return {};
  // The array that these are here, not the object that a string is.
  if (e.kind == ExprKind::FunctionName)
    return type.element();
  if (e.kind != ExprKind::This)
    return type;
  // The value of this has no qualifiers, but decltype(this) has.
  QualType own = u.operators.thisTypeIn(cx);
  if (own && Operators::isInLambda(cx))
    for (const Capture &c : u.operators.currentCaptures(cx))
      if (c.is_this)
        own = c.field->type;
  return own && own->isPointer() ? type.with(own.quals() & QualType::Restrict) : type;
}

NodeId Expressions::initializer(const Cx &cx, QualType &type, InitStyle style, std::span<ExprTree *const> init,
                                SourceLoc loc, const TypeTree *declared) {
  const bool is_deduced = u.init.containsAuto(type) || type->kind == TypeKind::TemplateId;
  if (hasError(init)) {
    if (is_deduced)
      type = u.types.get(TypeKind::Dependent);
    return u.nodes.open(cx, loc);
  }
  if (!u.options.lang.isCXX() && (style != InitStyle::None || !is_deduced)) {
    const bool is_exact = cx.initialized_variable && cx.initialized_variable->kind == DeclKind::Variable &&
                          static_cast<const Variable *>(cx.initialized_variable)->is_constexpr;
    return style == InitStyle::None ? NodeId::None : initializerInC(cx, type, *init[0], loc, is_exact);
  }
  if (style != InitStyle::None) {
    SmallVector<NodeId> args;
    if (!checkList(cx, init, args))
      return Bad;
    const InitKind kind = style == InitStyle::Copy || style == InitStyle::CopyList ? InitKind::Copy : InitKind::Direct;
    const bool is_list = style != InitStyle::Direct && cx.node(args[0]).is(NodeKind::BracedList);
    if (is_deduced && !u.init.deduceInitialized(cx, type, args, is_list, kind, loc, declared))
      return Bad;
    if (style != InitStyle::Direct)
      return u.init.initialize(cx, type, args[0], kind, loc);
    const NodeId value = u.init.initializeDirect(cx, type, args, loc);
    if (value != Bad && value != NodeId::None && type->isArray() && type->is_unbounded)
      type = u.types.qualified(cx.typeOf(value), type.quals());
    return value;
  }
  if (type->kind == TypeKind::TemplateId && !u.init.deduceInitialized(cx, type, {}, false, InitKind::Direct, loc))
    return Bad;
  const auto *v = cx.initialized_variable && cx.initialized_variable->kind == DeclKind::Variable
                      ? static_cast<const Variable *>(cx.initialized_variable)
                      : nullptr;
  const std::string name = v && v->name ? "'" + std::string(v->name->name) + "' " : "";
  if (u.init.containsAuto(type))
    return cx.fail(loc, "declaration of variable " + name + "with deduced type '" + u.print(type) +
                            "' requires an initializer");
  if (type->isReference())
    return cx.fail(loc, "declaration of reference variable " + name + "requires an initializer");
  if (v && type->isArray() && type->is_unbounded)
    return cx.fail(loc, "definition of variable with array type needs an explicit size or an initializer");
  const NodeId value = u.init.initializeDefault(cx, type, loc);
  const bool is_constexpr = v && v->is_constexpr;
  if (value != Bad && (is_constexpr || Classes::isTopConst(type)) && !u.init.hasDefaultValue(cx, type))
    return cx.fail(loc, is_constexpr && v->name && !type->isRecord()
                            ? "constexpr variable " + name + "must be initialized by a constant expression"
                            : "default initialization of an object of const type '" + u.print(type) + "'" +
                                  (type->isRecord() ? " without a user-provided default constructor" : ""));
  return value;
}
} // namespace lamvil::front
