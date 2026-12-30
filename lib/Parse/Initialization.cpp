//===- Initialization.cpp - How objects of C++ get their values -----------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Lists in braces
//===----------------------------------------------------------------------===//

NodeId Parser::parseInitializerClause() { return at(Tok::LBrace) ? parseBracedList() : parseAssignment(); }

NodeId Parser::parseBracedList() {
  const SourceLoc loc = t->loc;
  const bool outer_end = std::exchange(is_greater_end, false);
  expect(Tok::LBrace);
  std::vector<NodeId> items;
  while (!failed() && !at(Tok::RBrace)) {
    if (at(Tok::Dot) && peek().is(Tok::Identifier) && (peek(2).is(Tok::Equal) || peek(2).is(Tok::LBrace))) {
      next();
      Identifier *name = t->ident;
      const SourceLoc name_loc = t->loc;
      next();
      accept(Tok::Equal);
      NodeId value = parseInitializerClause();
      NodeId d = add(NodeKind::Designator, typeOf(value), name_loc, value);
      node(d).name = name;
      items.push_back(d);
    } else if (at(Tok::Dot) || (at(Tok::LBracket) && !isLambdaAt(t))) {
      unsupported(t->loc, "designator of C");
    } else {
      parseExpandable(items, [&] { return parseInitializerClause(); });
    }
    if (!accept(Tok::Comma))
      break;
  }
  expect(Tok::RBrace);
  is_greater_end = outer_end;
  if (failed())
    return errorNode(loc);
  return bracedList(items, loc);
}

NodeId Parser::bracedList(std::span<const NodeId> items, SourceLoc loc) {
  const uint32_t first = body->lists.extend(items.size());
  std::copy(items.begin(), items.end(), body->lists.begin() + first);
  return add(NodeKind::BracedList, types.get(TypeKind::BracedList), loc, NodeId::None, NodeId(first),
             NodeId(items.size()));
}

std::vector<NodeId> Parser::listOf(NodeId list) {
  const std::span<const NodeId> items = body->list(node(list));
  return {items.begin(), items.end()};
}

// T of a std::initializer_list<T>, or null.
QualType Parser::initializerListElement(QualType t) {
  if (!t->isRecord() || !t->record->instance || !t->record->instance->from || !t->record->name ||
      t->record->name->name != "initializer_list")
    return {};
  const DeclScope *s = t->record->instance->from->scope;
  if (!s || !s->owner || !s->owner->name || s->owner->name->name != "std")
    return {};
  return t->record->instance->args[0].type;
}

//===----------------------------------------------------------------------===//
// Temporaries
//===----------------------------------------------------------------------===//

bool Parser::needsDestructor(QualType t) {
  t = elementOf(t);
  return t->isRecord() && !t->record->has_trivial_destructor;
}

// An object that has the value.
NodeId Parser::materialize(NodeId value, SourceLoc loc) {
  const QualType type = typeOf(value);
  Variable *v = createLocal(type, nullptr, loc);
  v->function = function;
  v->is_temporary = true;
  if (!is_unevaluated && elementOf(type)->isRecord())
    useDestructor(*elementOf(type)->record, loc);
  num_temporaries += needsDestructor(type) && !is_unevaluated;
  NodeId e = add(NodeKind::CompoundLiteral, type, loc, value);
  node(e).decl = v;
  node(e).flags = Node::LValue | Node::XValue;
  return e;
}

// The object that a class value or a glvalue is.
NodeId Parser::objectOf(NodeId e, SourceLoc loc) {
  const Node &n = node(e);
  if (n.isLValue() || (!n.type->isAggregate() && !n.type->isScalar()) || n.type->isFunction())
    return e;
  return materialize(e, loc);
}

// Ends the full-expression: its temporaries are destroyed.
NodeId Parser::fullExpression(NodeId e) {
  if (!named_constants.empty())
    captureConstants();
  if (!std::exchange(num_temporaries, 0) || failed())
    return e;
  const Node n = node(e);
  NodeId r = add(NodeKind::FullExpr, n.type, n.loc, e);
  node(r).flags = n.flags & (Node::LValue | Node::XValue);
  return r;
}

NodeId Parser::toXValue(NodeId e, SourceLoc loc) {
  const Node n = node(e);
  if (!n.isLValue() || n.isXValue() || n.type->isFunction())
    return e;
  // The node may be used elsewhere, too.
  if (n.is(NodeKind::Member) || n.is(NodeKind::DeclRef) || n.is(NodeKind::Deref) || n.is(NodeKind::ToBase) ||
      n.is(NodeKind::ToDerived)) {
    NodeId r = body->nodes.push(n);
    // Not the name any more: decltype gives a reference.
    node(r).flags |= Node::XValue | Node::Paren;
    return r;
  }
  NodeId r = dereference(addressOfObject(e, loc), loc);
  node(r).flags |= Node::XValue;
  return r;
}

// `value`: a reference as an object. The result is what it refers to.
NodeId Parser::referTo(NodeId value, SourceLoc loc) {
  const QualType type = typeOf(value);
  NodeId r = add(NodeKind::Deref, type.element(), loc, value);
  node(r).flags = Node::LValue;
  if (type->kind == TypeKind::RValueReference && !type.element()->isFunction() && node(value).is(NodeKind::Call))
    node(r).flags |= Node::XValue;
  return r;
}

NodeId Parser::addressOfObject(NodeId e, SourceLoc loc) {
  const Node n = node(e);
  if (n.is(NodeKind::Deref)) {
    const QualType pointer = types.pointerTo(n.type);
    return typeOf(n.a)->isPointer() && typeOf(n.a) == pointer ? n.a : cast(n.a, pointer);
  }
  if (n.is(NodeKind::OverloadSet))
    return addressOf(e, loc);
  if (!n.isLValue() && n.type->isAggregate())
    e = materialize(e, loc);
  if (isBitField(e)) {
    fail(loc, n.is(NodeKind::Element) ? "address of vector element requested" : "address of bit-field requested");
    return errorNode(loc);
  }
  return add(NodeKind::AddressOf, types.pointerTo(n.type), loc, e);
}

// Nor has an element of a vector an address.
bool Parser::isBitField(NodeId e) {
  const Node &n = node(e);
  if (n.is(NodeKind::Element))
    return n.isLValue();
  if (n.is(NodeKind::Member))
    return static_cast<const Field *>(n.decl)->is_bit_field;
  if (n.is(NodeKind::Comma))
    return n.isLValue() && isBitField(n.b);
  if (n.is(NodeKind::Assign) || n.is(NodeKind::Update))
    return n.isLValue() && isBitField(n.a);
  if (n.is(NodeKind::Conditional))
    return n.isLValue() && (isBitField(n.b) || isBitField(n.c));
  return false;
}

// Whether the value of a reference is the address of a temporary or a part of one.
bool Parser::refersToTemporary(NodeId e) {
  const Node n = node(e);
  switch (n.kind) {
  case NodeKind::FullExpr:
  case NodeKind::Cast:
  case NodeKind::AddressOf:
  case NodeKind::Decay:
  case NodeKind::ToBase:
  case NodeKind::ToDerived:
  case NodeKind::Member:
    return refersToTemporary(n.a);
  case NodeKind::Deref:
    return node(n.a).is(NodeKind::AddressOf) && refersToTemporary(n.a);
  case NodeKind::Comma:
    return refersToTemporary(n.b);
  case NodeKind::CompoundLiteral:
    return static_cast<const Variable *>(n.decl)->is_temporary;
  default:
    return false;
  }
}

// The temporaries that a reference or an initializer list refers to live as long as the variable.
void Parser::extendTemporaries(NodeId e, bool is_static) {
  if (e == NodeId::None)
    return;
  const Node n = node(e);
  switch (n.kind) {
  case NodeKind::FullExpr:
  case NodeKind::Cast:
  case NodeKind::AddressOf:
  case NodeKind::Decay:
  case NodeKind::ToBase:
  case NodeKind::ToDerived:
  case NodeKind::Member:
  case NodeKind::MemberAccess:
    return extendTemporaries(n.a, is_static);
  case NodeKind::Deref:
    // static_cast<T &&>(temporary)
    if (node(n.a).is(NodeKind::AddressOf) || node(n.a).is(NodeKind::Cast) || node(n.a).is(NodeKind::Decay) ||
        node(n.a).is(NodeKind::PointerAdd))
      extendTemporaries(n.a, is_static);
    return;
  case NodeKind::PointerAdd:
    // An element of an array.
    if (node(n.a).is(NodeKind::Decay))
      extendTemporaries(n.a, is_static);
    return;
  case NodeKind::Comma:
    return extendTemporaries(n.b, is_static);
  case NodeKind::Conditional:
    if (n.isLValue())
      extendTemporaries(n.b, is_static), extendTemporaries(n.c, is_static);
    return;
  case NodeKind::InitList:
    for (const Init &i : body->initsOf(n))
      if (typeOf(i.value)->isReference() || node(i.value).is(NodeKind::InitList) || node(i.value).is(NodeKind::Decay))
        extendTemporaries(i.value, is_static);
    return;
  case NodeKind::CompoundLiteral: {
    auto *v = const_cast<Variable *>(static_cast<const Variable *>(n.decl));
    if (!v->is_temporary)
      return;
    v->is_extended = true;
    if (is_static) {
      if (!v->extended_by) {
        v->extended_by = const_cast<Variable *>(static_cast<const Variable *>(initialized_variable));
        v->temporary_number = v->extended_by->num_temporaries++;
        // That of "const int &r = 1" is constant, too.
        if (const QualType t = v->extended_by->type; t->isReference() && t.element().unqualified() == v->type)
          v->type = t.element();
      }
      v->is_local = false;
      v->linkage = Linkage::None;
      v->tls = v->extended_by->tls;
      v->is_defined = v->is_used = true;
      v->init = n.a;
      v->body = body;
    }
    if (n.a != NodeId::None)
      extendTemporaries(n.a, is_static);
    if (is_static)
      v->has_dynamic_init = needsDynamicInitialization(*v);
    return;
  }
  default:
    return;
  }
}

//===----------------------------------------------------------------------===//
// Implicit conversions
//===----------------------------------------------------------------------===//

// `e`: the null pointer that becomes one of `type`.
NodeId Parser::nullMemberPointer(NodeId e, QualType type, SourceLoc loc) {
  const NodeId null = constantMemberPointer(type, loc);
  return node(e).is(NodeKind::IntConst) ? null : add(NodeKind::Comma, type, loc, e, null);
}

NodeId Parser::constantMemberPointer(QualType type, SourceLoc loc) {
  // No member is at -1; a function has two words.
  if (!type.element()->isFunction())
    return constant(-1, type, loc);
  const NodeId n = add(NodeKind::MemberConstant, type, loc, NodeId::None, NodeId(0));
  node(n).decl = nullptr;
  return n;
}

// `to`: a scalar type that the standard conversions reach.
NodeId Parser::applyStandard(NodeId e, QualType to, SourceLoc loc) {
  to = to.unqualified();
  bool throws = true;
  if (node(e).is(NodeKind::OverloadSet)) {
    Function *f = to->isBool() ? onlyFunction(e) : functionOfType(e, to);
    if (f && !to->isBool() && !checkAddress(*f, e, loc))
      return errorNode(loc);
    if (!f || failed()) {
      fail(loc, "address of overloaded function does not match the type '" + print(to) + "'");
      return errorNode(loc);
    }
    e = addressOfFunction(*f, node(e).extra, loc);
    throws = !types.has_noexcept_types && !to->isBool() && to.element().isNoexcept() && !isNoexcept(*f);
  }
  e = rvalue(e);
  if (failed())
    return e;
  const QualType from = typeOf(e);
  if (!types.has_noexcept_types && throws && (to->isPointer() || to->isMemberPointer()) && to.element()->isFunction() &&
      to.element().isNoexcept() && from->kind == to->kind && !from.element().isNoexcept() &&
      !complain(loc, "target exception specification is not superset of source"))
    return errorNode(loc);
  if (from->canonical == to->canonical)
    return e;
  if (to->isMemberPointer()) {
    if (!from->isMemberPointer())
      return nullMemberPointer(e, to, loc);
    if (from->params[0]->canonical != to->params[0]->canonical)
      return adjustMemberPointer(e, to, loc);
    return cast(e, to);
  }
  if (to->isPointer() && from->isPointer() && isBaseOf(to.element(), from.element()))
    return checkBaseAccess(*from.element()->record, *to.element()->record, loc) ? pointerToBase(e, to, loc)
                                                                                : errorNode(loc);
  if (to->isBool() && from->isMemberPointer())
    return add(NodeKind::Cast, to, loc, e);
  return cast(e, to);
}

// Calls the constructor or conversion function that the conversion found.
NodeId Parser::convertByFunction(NodeId e, const Conversion &c, QualType type, SourceLoc loc) {
  if (c.kind == Conversion::Standard)
    return applyStandard(e, type, loc);
  if (c.is_ambiguous || !c.function) {
    fail(loc, "conversion from '" + print(typeOf(e)) + "' to '" + print(type) + "' is ambiguous");
    return errorNode(loc);
  }
  Function &f = *c.function;
  if (f.function_kind == FunctionKind::Constructor)
    return constructWith(f, type.unqualified(), {&e, 1}, loc);
  NodeId value = callMember(f, e, {}, loc);
  if (failed())
    return value;
  if (type->isReference())
    return value;
  if (type->isRecord())
    return convertCopy(type, value, "converting to", loc);
  return applyStandard(value, type, loc);
}

// Why a value of another type cannot be used, as clang says it.
std::string Parser::conversionProblem(const char *what, QualType type, NodeId e) {
  const QualType from = typeOf(e);
  const std::string to_type = "'" + print(type) + "'", from_type = "'" + print(from) + "'";
  enum { Assign, Initialize, Pass, Return, Other } use = Other;
  const std::string_view w = what;
  if (w.starts_with("assigning"))
    use = Assign;
  else if (w.starts_with("initializing"))
    use = Initialize;
  else if (w.starts_with("passing"))
    use = Pass;
  else if (w.starts_with("returning"))
    use = Return;
  if (use == Other)
    return w.starts_with("converting to")
               ? "value of type " + from_type + " is not implicitly convertible to " + to_type
               : std::string(what) + " " + to_type + " with an expression of type " + from_type;
  if (is_cxx && use != Assign) {
    if (type->isRecord() || from->isRecord())
      return use == Return ? "no viable conversion from returned value of type " + from_type +
                                 " to function return type " + to_type
                           : "no viable conversion from " + from_type + " to " + to_type;
    const char *const object = use == Initialize ? "a variable" : use == Pass ? "a parameter" : "return object";
    return std::string("cannot initialize ") + object + " of type " + to_type + " with an " +
           (node(e).isLValue() ? "lvalue" : "rvalue") + " of type " + from_type;
  }
  if (type->isPointer() && from->isPointer() && use == Assign && isSameUnqualified(type.element(), from.element()))
    return "assigning to " + to_type + " from " + from_type + " discards qualifiers";
  const bool to_pointer = type->isPointer(), from_pointer = from->isPointer();
  const char *const problem = to_pointer && from_pointer && !type.element()->isVoid() && !from.element()->isVoid()
                                  ? "incompatible pointer types"
                              : to_pointer && from->isInteger()   ? "incompatible integer to pointer conversion"
                              : from_pointer && type->isInteger() ? "incompatible pointer to integer conversion"
                                                                  : nullptr;
  const std::string start = problem ? std::string(problem) + " " : "";
  const std::string of = problem ? "of type " : "of incompatible type ";
  switch (use) {
  case Assign:
    return start + "assigning to " + to_type + (problem ? " from " : " from incompatible type ") + from_type;
  case Initialize:
    return start + "initializing " + to_type + " with an expression " + of + from_type;
  case Pass:
    return start + "passing " + from_type + " to parameter " + of + to_type;
  default:
    return start + "returning " + from_type + " from a function with " + (problem ? "" : "incompatible ") +
           "result type " + to_type;
  }
}

NodeId Parser::noConversion(NodeId e, QualType type, const char *what, SourceLoc loc) {
  if (!failed())
    fail(loc, conversionProblem(what, type, e));
  return errorNode(loc);
}

// The value of an object that is initialized with "= e", or a parameter or result.
NodeId Parser::convertCopy(QualType type, NodeId e, const char *what, SourceLoc loc) {
  if (failed())
    return e;
  if (type->isReference())
    return bindReference(type, e, loc);
  if (node(e).is(NodeKind::BracedList))
    return initializeList(type, e, InitKind::Copy, loc);
  type = type.unqualified();
  if (type->kind == TypeKind::Atomic)
    type = type.element();
  const QualType from = typeOf(e);
  if (type->isRecord()) {
    if (!requireComplete(type, loc) || !checkConcrete(type, loc))
      return errorNode(loc);
    if (from->isRecord() && (from->record == type->record || isBaseOf(type, from)))
      return copyClass(type, e, loc);
  } else if (type->isArithmetic() && !type->isEnum() && from->isArithmetic() &&
             !(from->isEnum() && from->enumeration->is_scoped)) {
    if (from->isComplex() && !type->isComplex() && !type->isBool()) {
      fail(loc, "implicit conversion from '" + print(from) + "' to '" + print(type) + "' is not permitted in C++");
      return errorNode(loc);
    }
    return cast(rvalue(e), type);
  } else if (type->isArray() || type->isFunction()) {
    return noConversion(e, type, what, loc);
  }
  const Conversion c = conversionTo(e, type);
  if (!c)
    return noConversion(e, type, what, loc);
  return convertByFunction(e, c, type, loc);
}

// A new object of the class from one of it or of a derived class.
NodeId Parser::copyClass(QualType type, NodeId e, SourceLoc loc, bool with_explicit) {
  const Node n = node(e);
  Record &r = *type->record;
  if (!n.isLValue() && n.type->record == &r)
    return e;
  if (n.type->record == &r && !r.has_user_constructor && r.is_trivially_copyable && r.is_passed_as_bytes) {
    const SpecialMember kind = n.isXValue() ? SpecialMember::MoveConstructor : SpecialMember::CopyConstructor;
    const Function *f = selectSpecial(r, kind, n.type.isConst());
    if (f && f->is_trivial && !n.type.isVolatile()) {
      noteDropped(*f, loc);
      return add(NodeKind::Load, type.unqualified(), loc, e);
    }
  }
  if (copied_class == &r) {
    fail(loc, "no matching constructor for initialization of '" + print(type) + "'");
    return errorNode(loc);
  }
  const Record *const outer = std::exchange(copied_class, &r);
  const NodeId value = constructFrom(type, {&e, 1}, with_explicit, loc);
  copied_class = outer;
  return value;
}

// Why a reference cannot be bound to the value.
void Parser::failToBind(QualType type, NodeId e, SourceLoc loc) {
  const QualType target = type.element(), from = typeOf(e);
  const bool is_lvalue = node(e).isLValue() && !node(e).isXValue();
  const bool is_related = isReferenceRelated(target, from);
  const std::string to = "reference to type '" + print(target) + "' ", what = " of type '" + print(from) + "'";
  if (type->isLValueReference() && (!isTopConst(target) || target.isVolatile())) {
    if (isBitField(e) && is_related)
      return fail(loc, node(e).is(NodeKind::Element) ? "non-const reference cannot bind to vector element"
                                                     : "non-const reference cannot bind to bit-field");
    if (is_lvalue && is_related)
      return fail(loc, "binding reference of type '" + print(target) + "' to value" + what + " drops " +
                           (isTopConst(from) && !isTopConst(target) ? "'const'" : "'volatile'") + " qualifier");
    return fail(loc, (isTopConst(target) ? "volatile lvalue " : "non-const lvalue ") + to + "cannot bind to a " +
                         (is_lvalue ? "value of unrelated type '" + print(from) + "'" : "temporary" + what));
  }
  if (type->kind == TypeKind::RValueReference && is_lvalue && is_related)
    return fail(loc, "rvalue " + to + "cannot bind to lvalue" + what);
  if (from->isRecord() || target->isRecord())
    return fail(loc, "no viable conversion from '" + print(from) + "' to '" + print(target) + "'");
  fail(loc, to + "could not bind to an " + (is_lvalue ? "lvalue" : "rvalue") + what);
}

// `type`: a reference. Returns its value, which is an address with that type.
NodeId Parser::bindReference(QualType type, NodeId e, SourceLoc loc, bool with_explicit) {
  const QualType target = type.element();
  auto address = [&](NodeId object) {
    if (failed())
      return object;
    return cast(addressOfObject(object, loc), type);
  };
  if (node(e).is(NodeKind::Designator))
    e = node(e).a;
  if (node(e).is(NodeKind::BracedList)) {
    const std::vector<NodeId> items = listOf(e);
    if (items.size() == 1 && !node(items[0]).is(NodeKind::BracedList) && !node(items[0]).is(NodeKind::Designator) &&
        (typeOf(items[0])->kind == TypeKind::Overload || isReferenceRelated(target, typeOf(items[0]))))
      return bindReference(type, items[0], loc);
    if (type->isLValueReference() && !isTopConst(target)) {
      fail(loc,
           "non-const lvalue reference to type '" + print(target) + "' cannot bind to an initializer list temporary");
      return errorNode(loc);
    }
    QualType object_type = types.unqualified(target);
    NodeId value = initializeList(object_type, e, InitKind::Copy, loc);
    if (failed())
      return value;
    if (value == NodeId::None)
      value = add(NodeKind::InitList, object_type, loc, NodeId::None, NodeId(0), NodeId(0));
    return address(materialize(value, loc));
  }
  Conversion c;
  // Explicit functions compete with the others.
  if (with_explicit && typeOf(e)->isRecord() && !isReferenceRelated(target, typeOf(e))) {
    c = userConversion(e, type, true);
    if (!c && !failed() && type->isLValueReference() && target.isConst())
      c = userConversion(e, types.referenceTo(target, true), true);
  }
  if (!c)
    c = conversionTo(e, type);
  if (!c || failed()) {
    if (!failed())
      failToBind(type, e, loc);
    return errorNode(loc);
  }
  if (node(e).is(NodeKind::OverloadSet)) {
    if (target->isFunction()) {
      Function *f = functionOfType(e, target);
      if (!checkAddress(*f, e, loc))
        return errorNode(loc);
      noteUse(*f, loc);
      return cast(add(NodeKind::Decay, types.pointerTo(f->type), loc, reference(f, loc)), type);
    }
    return address(materialize(convertByFunction(e, c, types.unqualified(target), loc), loc));
  }
  const QualType from = typeOf(e);
  if (c.kind == Conversion::User) {
    if (c.is_ambiguous || !c.function) {
      fail(loc, "reference initialization of type '" + print(type) + "' with initializer of type '" + print(from) +
                    "' is ambiguous");
      return errorNode(loc);
    }
    NodeId value = c.function->function_kind == FunctionKind::Constructor
                       ? constructWith(*c.function, types.unqualified(target), {&e, 1}, loc)
                       : buildCall(*c.function, e, {}, loc);
    if (failed())
      return value;
    if (target->isFunction() && node(value).isLValue())
      return cast(rvalue(value), type);
    if (!isReferenceRelated(target, typeOf(value)))
      value = convertCopy(types.unqualified(target), value, "converting to", loc);
    e = value;
  } else if (!isReferenceRelated(target, from) || isBitField(e)) {
    // A temporary with the converted value.
    NodeId value = convertCopy(types.unqualified(target), e, "converting to", loc);
    return failed() ? value : address(materialize(value, loc));
  }
  if (typeOf(e)->isFunction())
    return cast(rvalue(e), type);
  if (!node(e).isLValue()) {
    if (typeOf(e)->isScalar() && typeOf(e)->canonical != target->canonical)
      e = cast(e, target);
    e = materialize(e, loc);
  }
  if (target->isRecord() && typeOf(e)->record != target->record &&
      checkBaseAccess(*typeOf(e)->record, *target->record, loc))
    e = toBase(e, *target->record, loc);
  return address(e);
}

// As a condition: explicit conversions to bool count.
NodeId Parser::contextualBool(NodeId e) {
  const SourceLoc loc = locOf(e);
  const QualType bool_type = types.get(TypeKind::Bool);
  if (failed())
    return e;
  if (typeOf(e)->isRecord()) {
    const Conversion c = userConversion(e, bool_type, /*with_explicit=*/true);
    if (!c) {
      if (!failed())
        fail(loc, "value of type '" + print(typeOf(e)) + "' is not contextually convertible to 'bool'");
      return errorNode(loc);
    }
    return convertByFunction(e, c, bool_type, loc);
  }
  if (node(e).is(NodeKind::BracedList)) {
    const std::vector<NodeId> items = listOf(e);
    if (items.size() == 1)
      return contextualBool(items[0]);
  }
  const QualType type = typeOf(e);
  if (type->isEnum() && type->enumeration->is_scoped) {
    fail(loc, "value of type '" + print(type) + "' is not contextually convertible to 'bool'");
    return errorNode(loc);
  }
  e = rvalue(e);
  if (failed())
    return e;
  if (!typeOf(e)->isScalar()) {
    fail(loc, "value of type '" + print(typeOf(e)) + "' is not contextually convertible to 'bool'");
    return errorNode(loc);
  }
  if (typeOf(e)->isBool())
    return e;
  return typeOf(e)->isMemberPointer() ? add(NodeKind::Cast, bool_type, loc, e) : cast(e, bool_type);
}

//===----------------------------------------------------------------------===//
// Constructors
//===----------------------------------------------------------------------===//

NodeId Parser::defaultArgument(Variable &p, SourceLoc loc) {
  if (!p.default_token) {
    fail(loc, "missing argument");
    return errorNode(loc);
  }
  if (p.is_evaluating) {
    fail(loc, "recursive evaluation of a default argument");
    return errorNode(loc);
  }
  p.is_evaluating = true;
  const Token *const after = std::exchange(t, &tokens[p.default_token]);
  const bool half = std::exchange(is_half_read, false), end = std::exchange(is_greater_end, false);
  const uint16_t outer_hidden = std::exchange(hidden_depth, depth());
  const SourceLoc outer_loc = std::exchange(default_loc, default_loc ? default_loc : loc);
  NodeId value;
  {
    NamesGuard guard(*this);
    if (p.init_scope)
      names = p.init_scope;
    names_depth = depth();
    const auto it = default_names.find(&p);
    const auto *const outer_unusable = std::exchange(unusable, it == default_names.end() ? nullptr : &it->second);
    const ScopeGuard scope(*this);
    if (unusable)
      for (Decl *d : *unusable)
        if (d->name)
          bind(d);
    NodeId e = parseInitializerClause();
    unusable = outer_unusable;
    value = failed() ? e : convertCopy(p.type, e, "passing to a parameter of type", loc);
  }
  p.is_evaluating = false;
  default_loc = outer_loc;
  if (failed())
    return errorNode(loc);
  hidden_depth = outer_hidden;
  t = after, is_half_read = half, is_greater_end = end;
  return value;
}

// Converts the arguments to the types of the parameters and adds those that are not written.
void Parser::convertArguments(Function &f, std::span<const NodeId> args, std::vector<NodeId> &out, SourceLoc loc) {
  const size_t num_params = f.type->params.size();
  for (size_t i = 0; i != args.size() && !failed(); ++i) {
    if (i < num_params)
      out.push_back(passedArgument(f.type.raw()->params[i], args[i]));
    else
      out.push_back(variadicArgument(args[i]));
  }
  for (size_t i = args.size(); i < num_params && !failed(); ++i) {
    out.push_back(defaultArgument(*f.params[i], loc));
    noteTemporary(f.type.raw()->params[i], loc);
  }
}

// The function's own object is a temporary of the call.
void Parser::noteTemporary(QualType type, SourceLoc loc) {
  if (is_unevaluated || failed() || !type->isRecord())
    return;
  useDestructor(*type->record, loc);
  num_temporaries += needsDestructor(type);
}

NodeId Parser::passedArgument(QualType type, NodeId e) {
  const SourceLoc loc = locOf(e);
  e = convertCopy(type, e, "passing to a parameter of type", loc);
  noteTemporary(type, loc);
  return e;
}

NodeId Parser::variadicArgument(NodeId e) {
  const SourceLoc loc = locOf(e);
  if (typeOf(e)->isRecord()) {
    const Record &r = *typeOf(e)->record;
    if (is_unevaluated)
      return e;
    if (r.is_passed_as_bytes)
      return copyClass(typeOf(e).unqualified(), e, loc);
    fail(loc, "cannot pass object of non-trivial type '" + print(typeOf(e)) + "' through variadic function");
    return errorNode(loc);
  }
  e = rvalue(e);
  if (failed())
    return e;
  if (typeOf(e)->isInteger())
    return promote(e);
  if (typeOf(e)->kind == TypeKind::Float || typeOf(e)->kind == TypeKind::Float16)
    return cast(e, types.get(TypeKind::Double));
  if (typeOf(e)->kind == TypeKind::NullPtr)
    return cast(e, types.pointerTo(types.voidType()));
  if (typeOf(e)->isVoid() || !requireComplete(typeOf(e), loc))
    fail(loc, "argument type '" + print(typeOf(e)) + "' is incomplete");
  return e;
}

NodeId Parser::constructWith(Function &f, QualType type, std::span<const NodeId> args, SourceLoc loc) {
  if (f.is_deleted) {
    failDeleted(f, loc);
    return errorNode(loc);
  }
  if (!checkAccess(f, loc))
    return errorNode(loc);
  if (f.is_trivial && args.size() == 1) {
    NodeId e = args[0];
    if (!node(e).isLValue() && typeOf(e)->isRecord() && typeOf(e)->record == type->record)
      return e;
    if (typeOf(e)->isRecord() && (typeOf(e)->record == type->record || isBaseOf(type, typeOf(e)))) {
      e = objectOf(e, loc);
      if (typeOf(e)->record != type->record && checkBaseAccess(*typeOf(e)->record, *type->record, loc))
        e = toBase(e, *type->record, loc);
      noteDropped(f, loc);
      return failed() ? e : add(NodeKind::Load, type.unqualified(), loc, e);
    }
  }
  std::vector<NodeId> converted;
  convertArguments(f, args, converted, loc);
  if (failed())
    return errorNode(loc);
  // A conversion function makes the object that is copied.
  if (f.is_trivial && args.size() == 1 && typeOf(args[0])->isRecord() && f.type->params[0]->isReference()) {
    noteDropped(f, loc);
    return add(NodeKind::Load, type.unqualified(), loc, referTo(converted[0], loc));
  }
  noteUse(f, loc);
  const uint32_t first = body->lists.extend(converted.size());
  std::copy(converted.begin(), converted.end(), body->lists.begin() + first);
  NodeId r = add(NodeKind::Construct, type.unqualified(), loc, NodeId(first), NodeId(converted.size()));
  node(r).decl = &f;
  return isImmediateCall(f) ? evaluateImmediate(r, loc) : r;
}

void Parser::constructorsOf(const Record &r, size_t num_args, bool with_explicit, std::vector<Decl *> &out) {
  const Identifier *name = specialName("{ctor}");
  completeRecord(const_cast<Record &>(r));
  if (r.members.pending)
    readPending(r.members, name, num_args, with_explicit);
  for (Decl *d = r.members.findKnown(name); d; d = d->next)
    if (!d->is_hidden)
      out.push_back(d);
}

// The function of the class of `e` whose result is a value of the class: that is the object itself, without a copy.
Conversion Parser::conversionToValue(NodeId e, QualType type) {
  if (!typeOf(e)->isRecord() || isBaseOf(type, typeOf(e)) || !completeRecord(*typeOf(e)->record) || failed())
    return {};
  std::vector<Decl *> functions;
  collectConversions(*typeOf(e)->record, functions);
  if (functions.empty())
    return {};
  const Conversion c = userConversion(e, type, /*with_explicit=*/true);
  if (c.is_ambiguous || !c.function || c.function->function_kind != FunctionKind::Conversion ||
      !isSame(c.function->type.element().unqualified(), type.unqualified()))
    return {};
  return c;
}

NodeId Parser::constructFrom(QualType type, std::span<const NodeId> args, bool with_explicit, SourceLoc loc) {
  if (!requireComplete(type, loc) || !checkConcrete(type, loc))
    return errorNode(loc);
  std::vector<Decl *> constructors;
  constructorsOf(*type->record, args.size(), with_explicit, constructors);
  Function *f = resolve(constructors, NodeId::None, args, {}, with_explicit,
                        type->record->name ? type->record->name->name : "", loc);
  return f && !failed() ? constructWith(*f, type, args, loc) : errorNode(loc);
}

// The constructor for a list in braces. `takes_list`: it gets the whole list as its first argument.
Function *Parser::listConstructor(Record &r, NodeId list, bool with_explicit, bool &is_ambiguous, bool *takes_list) {
  std::vector<Decl *> all, for_lists;
  // One argument: the list as a whole.
  constructorsOf(r, 1, /*with_explicit=*/true, all);
  all.clear();
  constructorsOf(r, body->list(node(list)).size(), /*with_explicit=*/true, all);
  for (Decl *d : all) {
    const Decl *x = targetOf(d);
    const Function *f =
        x->kind == DeclKind::Template ? static_cast<const Template *>(x)->function : static_cast<const Function *>(x);
    if (f->type->params.empty() || f->num_required > 1)
      continue;
    QualType p = f->type->params[0];
    if (p->isReference())
      p = p.element();
    if (initializerListElement(p) || isDependentInitializerList(p))
      for_lists.push_back(d);
  }
  is_ambiguous = false;
  std::vector<Candidate> candidates;
  if (!for_lists.empty()) {
    addCandidates(for_lists, NodeId::None, {&list, 1}, {}, with_explicit, candidates);
    if (!candidates.empty() && !failed()) {
      if (takes_list)
        *takes_list = true;
      const Candidate *best = bestCandidate(candidates, is_ambiguous);
      return best ? best->function : nullptr;
    }
  }
  if (takes_list)
    *takes_list = false;
  const std::vector<NodeId> items = listOf(list);
  // A list with one element of the class does not go over conversion functions to it.
  const bool was_nested = is_nested_conversion;
  addCandidates(all, NodeId::None, items, {}, with_explicit, candidates);
  is_nested_conversion = was_nested;
  // {{...}} does not make an object of the class to copy it.
  if (items.size() == 1 && node(items[0]).is(NodeKind::BracedList))
    std::erase_if(candidates, [&](const Candidate &c) {
      QualType p = c.function->type->params[0];
      if (p->isReference())
        p = p.element();
      return p->isRecord() && p->record == &r && c.conversions[0].kind == Conversion::User;
    });
  if (candidates.empty() || failed())
    return nullptr;
  const Candidate *best = bestCandidate(candidates, is_ambiguous);
  return best ? best->function : nullptr;
}

//===----------------------------------------------------------------------===//
// Values without arguments
//===----------------------------------------------------------------------===//

// Whether default initialization gives an object of a const type a value.
bool Parser::hasDefaultValue(QualType type) {
  type = elementOf(type);
  if (!type->isRecord() || !completeRecord(*type->record))
    return false;
  const Record &r = *type->record;
  const Function *f = selectSpecial(r, SpecialMember::DefaultConstructor, false);
  if (f && !f->is_defaulted)
    return true;
  if (!f)
    return r.has_user_constructor;
  for (const Field *field : r.fields)
    if (!field->init_token && !field->is_mutable && !hasDefaultValue(field->type) &&
        (field->name || field->is_anonymous))
      return r.is_union && r.has_field_initializer;
  for (const BaseClass &b : r.bases)
    if (!hasDefaultValue(b.record->type))
      return false;
  return true;
}

// Without an initializer: None if nothing happens.
NodeId Parser::initializeDefault(QualType type, SourceLoc loc) {
  if (type->isArray()) {
    if (type->is_variable && elementOf(type)->isRecord() && !elementOf(type)->record->has_trivial_default_constructor) {
      unsupported(loc, "variable array of a class");
      return NodeId::None;
    }
    NodeId value = initializeDefault(type.element(), loc);
    if (value == NodeId::None || failed())
      return value;
    if (type->is_unbounded) {
      fail(loc, "definition of variable with array type needs an explicit size or an initializer");
      return NodeId::None;
    }
    return add(NodeKind::Fill, types.unqualified(type), loc, value);
  }
  if (!type->isRecord())
    return NodeId::None;
  if (!requireComplete(type, loc) || !checkConcrete(type, loc))
    return NodeId::None;
  if (type->record->has_trivial_default_constructor && !type->record->has_user_constructor)
    return NodeId::None;
  NodeId value = constructFrom(types.unqualified(type), {}, /*with_explicit=*/true, loc);
  if (!failed() && node(value).is(NodeKind::Construct) && static_cast<const Function *>(node(value).decl)->is_trivial)
    return NodeId::None;
  return value;
}

NodeId Parser::zeroValue(QualType type, SourceLoc loc) {
  type = types.unqualified(type);
  if (type->isMemberPointer())
    return constantMemberPointer(type, loc);
  if (type->isScalar() && !type->isComplex())
    return cast(constant(0, types.intType(), loc), type);
  if (type->isAggregate() && hasMemberPointer(type))
    return zeroWithMemberPointers(type, loc);
  return add(NodeKind::InitList, type, loc, NodeId::None, NodeId(body->inits.size()), NodeId(0));
}

// Whether an object with the value 0 does not consist of bytes that are 0.
bool Parser::hasMemberPointer(QualType type) {
  type = elementOf(type);
  if (type->isMemberPointer())
    return !type.element()->isFunction();
  if (!type->isRecord() || type->record->is_union)
    return false;
  for (const Field *f : type->record->fields)
    if (hasMemberPointer(f->type))
      return true;
  for (const BaseClass &b : type->record->bases)
    if (hasMemberPointer(b.record->type))
      return true;
  return false;
}

NodeId Parser::zeroWithMemberPointers(QualType type, SourceLoc loc) {
  std::vector<Init> entries;
  auto visit = [&](auto &self, QualType t, uint64_t offset) -> void {
    if (!hasMemberPointer(t))
      return;
    if (t->isArray()) {
      for (uint64_t i = 0; i != t->count; ++i)
        self(self, t.element(), offset + i * sizeOf(t.element()));
    } else if (t->isRecord()) {
      for (const BaseClass &b : t->record->bases)
        self(self, b.record->type, offset + b.offset);
      for (const Field *f : t->record->fields)
        self(self, f->type, offset + f->offset);
    } else {
      entries.push_back({offset, constantMemberPointer(t.unqualified(), loc), nullptr});
    }
  };
  visit(visit, type, 0);
  return initList(type, entries, loc);
}

NodeId Parser::initList(QualType type, std::span<const Init> entries, SourceLoc loc, NodeId object) {
  const uint32_t first = body->inits.extend(entries.size());
  std::copy(entries.begin(), entries.end(), body->inits.begin() + first);
  return add(NodeKind::InitList, types.unqualified(type), loc, object, NodeId(first), NodeId(entries.size()));
}

// With empty parentheses or braces.
NodeId Parser::initializeValue(QualType type, SourceLoc loc) {
  if (type->isReference()) {
    fail(loc, "reference to type '" + print(type.element()) + "' requires an initializer");
    return errorNode(loc);
  }
  if (type->isArray()) {
    const QualType element = elementOf(type);
    if (!element->isRecord())
      return zeroValue(type, loc);
    NodeId value = initializeValue(type.element(), loc);
    if (failed() || node(value).is(NodeKind::InitList))
      return failed() ? value : zeroValue(type, loc);
    return add(NodeKind::Fill, types.unqualified(type), loc, value);
  }
  if (!type->isRecord())
    return zeroValue(type, loc);
  if (!requireComplete(type, loc) || !checkConcrete(type, loc))
    return errorNode(loc);
  const Record &r = *type->record;
  const Function *f = selectSpecial(r, SpecialMember::DefaultConstructor, false);
  if (f && f->is_trivial) {
    if (!checkAccess(*f, loc))
      return errorNode(loc);
    noteDropped(*f, loc);
    return zeroValue(type, loc);
  }
  NodeId value = constructFrom(types.unqualified(type), {}, /*with_explicit=*/true, loc);
  if (!failed() && f && f->is_defaulted && node(value).is(NodeKind::Construct))
    node(value).extra |= ZeroFirst;
  return value;
}

//===----------------------------------------------------------------------===//
// Values with arguments
//===----------------------------------------------------------------------===//

// `e`: an expression or a list, after "=" or as the only list of a direct initialization. An array without a size
// gets it.
NodeId Parser::initialize(QualType &type, NodeId e, InitKind kind, SourceLoc loc) {
  NodeId value;
  if (type->isReference())
    value = bindReference(type, e, loc);
  else if (type->isArray())
    value = initializeArray(type, e, loc);
  else if (node(e).is(NodeKind::BracedList))
    value = initializeList(type, e, kind, loc);
  else
    value = convertCopy(type, e, "initializing", loc);
  // A pointer to a part of a temporary does not extend its life.
  if (!failed() && initialized_variable && value != NodeId::None && !type->isPointer())
    extendTemporaries(value, !static_cast<const Variable *>(initialized_variable)->is_local);
  return value;
}

NodeId Parser::initializeArray(QualType &type, NodeId e, SourceLoc loc, bool checks_narrowing) {
  if (isStringForArray(type, e))
    return stringInitializer(type, retypeString(e, type.element()));
  if (!node(e).is(NodeKind::BracedList)) {
    const Node n = node(e);
    // The array of a lambda or of a constant that is copied.
    if (n.type->isArray() && !n.isLValue())
      return e;
    const QualType element = type.element();
    if (n.is(NodeKind::String) && element->isBuiltinInteger() && !element->isBool()) {
      const TypeKind own = n.type.element()->kind;
      if (sizeOf(element) == 1)
        fail(loc, own == TypeKind::Char ? "initializing 'char8_t' array with plain string literal"
                                        : "initializing char array with wide string literal");
      else
        fail(loc, own == TypeKind::Char || own == TypeKind::Char8
                      ? "initializing wide char array with non-wide string literal"
                      : "initializing wide char array with incompatible wide string literal");
      return errorNode(loc);
    }
    fail(loc, "array initializer must be an initializer list" +
                  std::string(element->isInteger() && sizeOf(element) == 1 ? " or string literal" : ""));
    return errorNode(loc);
  }
  const std::vector<NodeId> items = listOf(e);
  if (items.size() == 1 && isStringForArray(type, items[0]))
    return stringInitializer(type, retypeString(items[0], type.element()));
  if (isVariable(type)) {
    if (!items.empty()) {
      fail(loc, "a variable array may not be initialized");
      return errorNode(loc);
    }
    return add(NodeKind::InitList, type.unqualified(), loc, NodeId::None, NodeId(body->inits.size()), NodeId(0));
  }
  AggregateState s;
  s.checks_narrowing = checks_narrowing;
  size_t index = 0;
  aggregateElements(s, type, 0, items, index, /*has_braces=*/true, loc);
  if (failed())
    return errorNode(loc);
  if (index != items.size()) {
    fail(locOf(items[index]), "excess elements in array initializer");
    return errorNode(loc);
  }
  if (type->is_unbounded)
    type = types.arrayOf(type.element(), s.num_elements);
  return initList(type, s.entries, loc);
}

// The string with elements of the type that the array has.
NodeId Parser::retypeString(NodeId e, QualType element) {
  const Node n = node(e);
  const StringLiteral s = body->strings[uint32_t(n.a)];
  return stringNode(s.bytes, types.unqualified(element), n.loc);
}

void Parser::addEntry(AggregateState &s, uint64_t offset, const Field *bit_field, NodeId value) {
  if (failed() || value == NodeId::None)
    return;
  const Node &n = node(value);
  // One with a destructor stays: it is destroyed if a later part throws.
  if (n.is(NodeKind::InitList) && n.a == NodeId::None && !bit_field && !n.type->isVector() && !n.type->isComplex() &&
      !needsDestructor(n.type)) {
    const std::span<const Init> inner = body->initsOf(n);
    for (const Init &i : std::vector<Init>(inner.begin(), inner.end()))
      s.entries.push_back({offset + i.offset, i.value, i.bit_field});
    return;
  }
  s.entries.push_back({offset, value, bit_field});
}

// One element or member from the next items; it may take several without braces of its own.
void Parser::aggregatePart(AggregateState &s, QualType type, uint64_t offset, const Field *bit_field,
                           std::span<const NodeId> items, size_t &index, SourceLoc loc) {
  NodeId item = items[index];
  if (node(item).is(NodeKind::Designator))
    item = node(item).a;
  if (type->isAggregate() && !node(item).is(NodeKind::BracedList) && !isStringForArray(type, item)) {
    const bool is_whole = type->isRecord() && !type->record->is_aggregate;
    if (!is_whole && !(type->isRecord() && conversionTo(item, type)) &&
        !(type->isArray() && typeOf(item)->isArray() && !node(item).isLValue())) {
      if (failed())
        return;
      const size_t before = index;
      if (type->isArray()) {
        aggregateElements(s, type, offset, items, index, /*has_braces=*/false, loc);
      } else {
        // A list of its own: the whole object is destroyed if a later part throws.
        AggregateState part{.type = types.unqualified(type), .checks_narrowing = s.checks_narrowing};
        aggregateElements(part, type, 0, items, index, /*has_braces=*/false, loc);
        if (!failed())
          addEntry(s, offset, nullptr,
                   initList(type, part.entries, loc, part.uses_object ? part.object : NodeId::None));
      }
      if (index == before && !failed() && typeOf(item)->isRecord())
        fail(locOf(item), "no viable conversion from '" + print(typeOf(item)) + "' to '" + print(type) + "'");
      return;
    }
  }
  ++index;
  if (type->isArray()) {
    QualType array = type;
    return addEntry(s, offset, nullptr, initializeArray(array, item, loc));
  }
  NodeId value = node(item).is(NodeKind::BracedList) ? initializeList(type, item, InitKind::Copy, loc)
                                                     : convertCopy(type, item, "initializing", locOf(item));
  if (!failed() && !node(item).is(NodeKind::BracedList) && s.checks_narrowing)
    checkNarrowing(item, type);
  addEntry(s, offset, bit_field, value);
}

void Parser::aggregateElements(AggregateState &s, QualType type, uint64_t offset, std::span<const NodeId> items,
                               size_t &index, bool has_braces, SourceLoc loc) {
  if (type->isArray()) {
    const QualType element = type.element();
    if (!requireComplete(element, loc))
      return;
    const uint64_t size = sizeOf(element), count = type->is_unbounded ? ~0ull : type->count;
    uint64_t i = 0;
    // An element that takes nothing would be followed by others without an end.
    for (size_t last = ~size_t(0); i != count && index != items.size() && index != last && !failed(); ++i) {
      last = index;
      aggregatePart(s, element, offset + i * size, nullptr, items, index, loc);
    }
    s.num_elements = i;
    if (type->is_unbounded || failed() || i == count)
      return;
    // Elements without a value of their own.
    const QualType last = elementOf(element);
    if (last->isRecord() || hasMemberPointer(last) || last->isReference()) {
      NodeId value = initializeEmpty(element, loc);
      if (failed() || (node(value).is(NodeKind::InitList) && !uint32_t(node(value).c)))
        return;
      s.entries.push_back(
          {offset + i * size, add(NodeKind::Fill, types.arrayOf(element, count - i), loc, value), nullptr});
    }
    return;
  }
  Record &r = *type->record;
  if (!requireComplete(type, loc))
    return;
  if (!r.is_union)
    for (const BaseClass &b : r.bases) {
      const Node item = index != items.size() ? node(items[index]) : Node();
      if (index != items.size() && !item.isLValue() && item.type->isRecord() && item.type->record == b.record)
        addEntry(s, offset + b.offset, nullptr,
                 initializeDirect(b.record->type, items.subspan(index++, 1), loc, /*is_base=*/true));
      else if (index != items.size() && !item.is(NodeKind::Designator))
        aggregatePart(s, b.record->type, offset + b.offset, nullptr, items, index, loc);
      else
        addEntry(s, offset + b.offset, nullptr, initializeEmpty(b.record->type, loc));
      if (failed())
        return;
    }
  bool has_value = false;
  for (const Field *f : r.fields) {
    if (failed())
      return;
    if (!f->name && !f->is_anonymous)
      continue;
    const Field *bits = f->is_bit_field ? f : nullptr;
    const uint64_t at_offset = offset + (bits ? 0 : f->offset);
    if (index != items.size() && !(r.is_union && has_value)) {
      const Node item = node(items[index]);
      if (!item.is(NodeKind::Designator) || (item.name == f->name && f->name)) {
        if (f->type->isArray() && f->type->is_unbounded) {
          unsupported(loc, "flexible array in an initializer");
          return;
        }
        aggregatePart(s, f->type, at_offset, bits, items, index, loc);
        has_value = true;
        continue;
      }
      if (f->is_anonymous && find(f->type->record->members, item.name)) {
        aggregateElements(s, f->type, at_offset, items, index, false, loc);
        has_value = true;
        continue;
      }
    }
    if (r.is_union) {
      // The default value of a member, if nothing else is given.
      if (f->init_token && index == items.size() && !has_value) {
        addEntry(s, at_offset, bits, memberOfAggregate(s, *f, loc));
        has_value = true;
      }
      continue;
    }
    if (f->init_token)
      addEntry(s, at_offset, bits, memberOfAggregate(s, *f, loc));
    else if (f->type->isReference())
      fail(loc, "reference member of type '" + print(f->type) + "' uninitialized");
    else if (!f->type->isArray() || !f->type->is_unbounded)
      if (f->type->isAggregate() || f->type->isMemberPointer())
        addEntry(s, at_offset, nullptr, initializeEmpty(f->type, loc));
  }
  if (has_braces && index != items.size() && node(items[index]).is(NodeKind::Designator))
    fail(locOf(items[index]), "field designator '" + std::string(node(items[index]).name->name) +
                                  "' does not refer to a field in '" + print(type) + "', or is out of order");
}

// The default initializer may use other members of the object that is made.
NodeId Parser::memberOfAggregate(AggregateState &s, const Field &f, SourceLoc loc) {
  // A member of an inner aggregate sees that one.
  const bool is_inner = !s.type || s.type->record != f.scope->owner;
  if (s.object == NodeId::None && !is_inner)
    s.object = opaque(types.pointerTo(s.type), loc);
  const NodeId object =
      is_inner ? opaque(types.pointerTo(static_cast<const Record *>(f.scope->owner)->type), loc) : s.object;
  const NodeId outer = std::exchange(initialized_object, object);
  const bool outer_uses = std::exchange(uses_initialized_object, false);
  Function *const outer_function = function;
  Variable *const outer_this = function ? std::exchange(function->this_param, nullptr) : nullptr;
  Lambda *const outer_lambda = std::exchange(lambda, nullptr);
  NodeId value = defaultMemberValue(f, loc, /*is_full=*/false);
  const bool is_used = uses_initialized_object;
  if (outer_function)
    outer_function->this_param = outer_this;
  lambda = outer_lambda;
  if (is_used && is_inner && !failed())
    unsupported(loc, "default member initializer that uses the object without braces of its own");
  s.uses_object |= is_used;
  initialized_object = outer, uses_initialized_object = outer_uses;
  return value;
}

// As with {}: also for an aggregate without a value in the list.
NodeId Parser::initializeEmpty(QualType type, SourceLoc loc) {
  return type->isRecord() ? initializeList(type, bracedList({}, loc), InitKind::Direct, loc)
                          : initializeValue(type, loc);
}

NodeId Parser::aggregateList(QualType type, std::span<const NodeId> items, SourceLoc loc, bool checks_narrowing) {
  AggregateState s;
  s.type = types.unqualified(type);
  s.checks_narrowing = checks_narrowing;
  size_t index = 0;
  aggregateElements(s, type, 0, items, index, /*has_braces=*/true, loc);
  if (failed())
    return errorNode(loc);
  if (index != items.size()) {
    fail(locOf(items[index]), "excess elements in " +
                                  std::string(type->isArray()    ? "array"
                                              : type->isRecord() ? (type->record->is_union ? "union" : "struct")
                                                                 : "scalar") +
                                  " initializer");
    return errorNode(loc);
  }
  if (type->record->has_flexible_array)
    flexible_end = 0;
  return initList(type, s.entries, loc, s.uses_object ? s.object : NodeId::None);
}

// Whether a list may initialize an aggregate, for overload resolution.
bool Parser::canInitializeAggregate(QualType type, std::span<const NodeId> items) {
  Trial trial(*this);
  const Decl *outer = std::exchange(initialized_variable, nullptr);
  aggregateList(type, items, 0, false);
  initialized_variable = outer;
  return !failed();
}

// The object of a std::initializer_list, which refers to an array.
NodeId Parser::makeInitializerList(QualType type, QualType element, NodeId list, SourceLoc loc) {
  const std::vector<NodeId> items = listOf(list);
  if (!requireComplete(element, loc))
    return errorNode(loc);
  if (!completeRecord(*type->record) || type->record->fields.size() != 2) {
    if (!failed())
      unsupported(loc, "std::initializer_list of another library");
    return errorNode(loc);
  }
  NodeId pointer;
  const QualType const_element = types.qualified(element, QualType::Const);
  if (items.empty()) {
    pointer = zeroValue(types.pointerTo(const_element), loc);
  } else {
    AggregateState s;
    const uint64_t size = sizeOf(element);
    for (size_t i = 0; i != items.size() && !failed(); ++i) {
      size_t index = 0;
      NodeId item = items[i];
      QualType part = element;
      if (part->isAggregate() && !node(item).is(NodeKind::BracedList))
        addEntry(s, i * size, nullptr, convertCopy(part, item, "initializing", loc));
      else
        aggregatePart(s, part, i * size, nullptr, {&item, 1}, index, loc);
    }
    if (failed())
      return errorNode(loc);
    const QualType array_type = types.arrayOf(const_element, items.size());
    NodeId array = materialize(initList(array_type, s.entries, loc), loc);
    node(array).type = const_cast<Decl *>(node(array).decl)->type = array_type;
    pointer = add(NodeKind::Decay, types.pointerTo(const_element), loc, array);
  }
  const Record &r = *type->record;
  const Init entries[] = {{r.fields[0]->offset, pointer, nullptr},
                          {r.fields[1]->offset,
                           r.fields[1]->type->isPointer() ? add(NodeKind::PointerAdd, typeOf(pointer), loc, pointer,
                                                                constant(items.size(), types.get(TypeKind::Long), loc))
                                                          : constant(items.size(), types.sizeType(), loc),
                           nullptr}};
  return initList(type, entries, loc);
}

NodeId Parser::initializeList(QualType type, NodeId list, InitKind kind, SourceLoc loc) {
  if (failed())
    return list;
  if (type->isReference())
    return bindReference(type, list, loc);
  if (type->isArray()) {
    QualType array = type;
    return initializeArray(array, list, loc);
  }
  type = type.unqualified();
  if (type->kind == TypeKind::Atomic)
    type = type.element();
  const std::vector<NodeId> items = listOf(list);
  if (type->isRecord()) {
    if (!requireComplete(type, loc) || !checkConcrete(type, loc))
      return errorNode(loc);
    Record &r = *type->record;
    const bool is_single =
        items.size() == 1 && !node(items[0]).is(NodeKind::BracedList) && !node(items[0]).is(NodeKind::Designator);
    if (is_single && r.is_aggregate && typeOf(items[0])->isRecord() &&
        (typeOf(items[0])->record == &r || isBaseOf(type, typeOf(items[0]))))
      return copyClass(type, items[0], loc, kind == InitKind::Direct);
    if (r.is_aggregate)
      return aggregateList(type, items, loc, true);
    if (QualType element = initializerListElement(type)) {
      if (is_single && typeOf(items[0])->isRecord() && typeOf(items[0])->record == &r)
        return copyClass(type, items[0], loc, kind == InitKind::Direct);
      return makeInitializerList(type, element, list, loc);
    }
    if (const Function *f = items.empty() ? selectSpecial(r, SpecialMember::DefaultConstructor, false) : nullptr) {
      if (f->is_explicit && kind == InitKind::Copy) {
        fail(loc, "chosen constructor is explicit in copy-initialization of '" + print(type) + "'");
        return errorNode(loc);
      }
      return initializeValue(type, loc);
    }
    bool is_ambiguous = false, takes_list = false;
    Function *f = listConstructor(r, list, /*with_explicit=*/true, is_ambiguous, &takes_list);
    if (!failed() && is_single && !takes_list && options.lang.standard >= LangOptions::CXX17)
      if (const Conversion c = conversionToValue(items[0], type);
          c && (kind == InitKind::Direct || !c.function->is_explicit))
        return convertByFunction(items[0], c, type, loc);
    if (failed())
      return errorNode(loc);
    if (!f) {
      fail(loc, std::string(is_ambiguous ? "ambiguous call to" : "no matching") +
                    " constructor for initialization of '" + print(type) + "' with a list " + describeArguments(items));
      return errorNode(loc);
    }
    if (f->is_explicit && kind == InitKind::Copy) {
      fail(loc, "chosen constructor is explicit in copy-initialization of '" + print(type) + "'");
      return errorNode(loc);
    }
    if (takes_list)
      return constructWith(*f, type, {&list, 1}, loc);
    if (is_single && typeOf(items[0])->isRecord() && typeOf(items[0])->record == &r)
      return copyClass(type, items[0], loc, kind == InitKind::Direct);
    for (size_t i = 0; i != items.size() && i < f->type->params.size(); ++i)
      checkNarrowing(items[i], f->type->params[i]);
    return failed() ? errorNode(loc) : constructWith(*f, type, items, loc);
  }
  if (type->isVector()) {
    std::vector<Init> entries;
    const uint64_t size = sizeOf(type.element());
    if (items.size() == 1 && typeOf(items[0])->isVector())
      return convertCopy(type, items[0], "initializing", loc);
    if (items.size() > type->count) {
      fail(loc, "excess elements in vector initializer");
      return errorNode(loc);
    }
    for (size_t i = 0; i != items.size(); ++i)
      entries.push_back({i * size, convertCopy(type.element(), items[i], "initializing", loc), nullptr});
    return initList(type, entries, loc);
  }
  if (items.empty())
    return zeroValue(type, loc);
  if (type->isComplex() && items.size() == 2) {
    NodeId real = convertCopy(type.element(), items[0], "initializing", loc);
    return add(NodeKind::MakeComplex, type, loc, real, convertCopy(type.element(), items[1], "initializing", loc));
  }
  if (items.size() != 1) {
    fail(loc, "excess elements in scalar initializer");
    return errorNode(loc);
  }
  if (node(items[0]).is(NodeKind::BracedList))
    return initializeList(type, items[0], kind, loc);
  // C++17: a value of an enumeration from its number.
  if (kind == InitKind::Direct && type->isEnum() && type->enumeration->is_fixed && typeOf(items[0])->isInteger() &&
      typeOf(items[0])->canonical != type->canonical) {
    checkNarrowing(items[0], type->enumeration->underlying);
    return failed() ? errorNode(loc) : cast(rvalue(items[0]), type);
  }
  checkNarrowing(items[0], type);
  if (failed())
    return errorNode(loc);
  return kind == InitKind::Direct ? initializeDirect(type, items, loc)
                                  : convertCopy(type, items[0], "initializing", loc);
}

// Values in lists have to fit.
void Parser::checkNarrowing(NodeId e, QualType type) {
  if (failed() || node(e).is(NodeKind::BracedList) || node(e).is(NodeKind::OverloadSet))
    return;
  if (type->isReference())
    type = type.element();
  if (typeOf(e)->isRecord() && type->isReal()) {
    // What the conversion function gives is what may not fit.
    const Conversion c = userConversion(e, type, /*with_explicit=*/false);
    if (!c.function || c.is_ambiguous || c.function->function_kind != FunctionKind::Conversion ||
        isSame(c.function->type.element().unqualified(), type.unqualified()))
      return;
    e = buildCall(*c.function, e, {}, locOf(e));
    if (failed())
      return;
  }
  const QualType from = typeOf(e);
  const bool is_pointer =
      type->isBool() && (from->isPointer() || from->isMemberPointer() || from->isArray() || from->isFunction());
  if (!is_pointer && (!type->isReal() || !from->isReal() || from->canonical == type->canonical))
    return;
  if (options.lang.standard < LangOptions::CXX11)
    return;
  const SourceLoc loc = locOf(e);
  auto narrows = [&](bool is_constant) {
    // Headers of the system may, but then a template with it does not fit either.
    if (!trial_depth && (options.narrowing || diags.sources.isSystem(loc)))
      return;
    fail(loc, is_constant
                  ? "constant expression evaluates to a value that cannot be narrowed to type '" + print(type) + "'"
                  : "non-constant-expression cannot be narrowed from type '" + print(from) + "' to '" + print(type) +
                        "' in initializer list");
  };
  if (is_pointer)
    return narrows(false);
  ConstantValue v;
  if (const Narrowing n = narrowing(e, type, v); n != Narrowing::None && !failed())
    narrows(n == Narrowing::Value);
}

// Whether a number loses something as the type `type`. `v`: the value of `e` if that decides.
Parser::Narrowing Parser::narrowing(NodeId e, QualType type, ConstantValue &v) {
  const QualType from = typeOf(e);
  const QualType source = underlying(from), target = underlying(type);
  if (source->isFloat()) {
    if (target->isInteger())
      return Narrowing::Type;
    if (source->kind <= target->kind)
      return Narrowing::None;
    if (!evaluate(*body, rvalue(e), v))
      return Narrowing::Type;
    const SoftFloat f(formatOf(source)), to(formatOf(target));
    const auto converted = f.convertTo(formatOf(target), v.bits);
    // In C++ rounding is no loss, but not to an infinity.
    return (is_cxx ? !f.isInfinite(v.bits) && to.isInfinite(converted)
                   : !f.isNaN(v.bits) && to.convertTo(formatOf(source), converted) != v.bits)
               ? Narrowing::Value
               : Narrowing::None;
  }
  if (target->isFloat()) {
    if (!evaluate(*body, rvalue(e), v))
      return Narrowing::Type;
    SoftFloat f(formatOf(target));
    unsigned __int128 back;
    return f.toInteger(f.fromInteger(v.bits, isSigned(source)), 128, true, back) && back == v.bits ? Narrowing::None
                                                                                                   : Narrowing::Value;
  }
  const unsigned a = widthOf(source), b = widthOf(target);
  const bool fits = isSigned(source) == isSigned(target) ? a <= b : !isSigned(source) && a < b;
  if (fits && !(target->isBool() && !source->isBool()))
    return Narrowing::None;
  if (from->isEnum() && !from->enumeration->is_fixed && !target->isBool()) {
    // Its values are those of the smallest bit-field for all enumerators.
    unsigned width = 1;
    bool is_signed = false;
    for (const EnumConstant *c : from->enumeration->constants) {
      width = std::max(width, unsigned(std::bit_width(uint64_t(c->value < 0 ? ~c->value : c->value))));
      is_signed |= c->value < 0;
    }
    if (width + (is_signed || isSigned(target)) <= b && (!is_signed || isSigned(target)))
      return Narrowing::None;
  }
  if (isBitField(e)) {
    const Field *f = static_cast<const Field *>(node(e).decl);
    if (node(e).is(NodeKind::Member) && f->bit_width + !isSigned(source) <= b)
      return Narrowing::None;
  }
  NodeId value = rvalue(e);
  if (failed())
    return Narrowing::None;
  if (!evaluate(*body, value, v) || v.kind != ConstantValue::Int || v.isBase())
    return Narrowing::Type;
  return wrap(v.bits, target) != v.bits || (target->isBool() && v.bits > 1) ? Narrowing::Value : Narrowing::None;
}

// With parentheses: all constructors and conversions count.
// `is_base`: a base, or the object of a delegating constructor. It always gets a constructor: a function that returns
// the class makes a whole object, with virtual bases at other places.
NodeId Parser::initializeDirect(QualType type, std::span<const NodeId> args, SourceLoc loc, bool is_base) {
  if (failed())
    return errorNode(loc);
  if (args.empty())
    return initializeValue(type, loc);
  if (type->isReference() && args.size() == 1) {
    NodeId value = bindReference(type, args[0], loc, /*with_explicit=*/true);
    if (!failed() && initialized_variable)
      extendTemporaries(value, !static_cast<const Variable *>(initialized_variable)->is_local);
    return value;
  }
  type = types.unqualified(type->kind == TypeKind::Atomic ? type.element() : type);
  if (type->isRecord()) {
    if (args.size() == 1 && typeOf(args[0])->isRecord() && typeOf(args[0])->record == type->record &&
        requireComplete(type, loc))
      return is_base && !node(args[0]).isLValue() ? constructFrom(type, args, /*with_explicit=*/true, loc)
                                                  : copyClass(type, args[0], loc, /*with_explicit=*/true);
    if (!requireComplete(type, loc) || !checkConcrete(type, loc))
      return errorNode(loc);
    auto convert = [&](const Conversion &c) {
      const NodeId value = failed() ? errorNode(loc) : convertByFunction(args[0], c, type, loc);
      const bool is_copied = is_base && !failed() && !c.function->type.element()->isReference();
      return is_copied ? initializeDirect(type, {&value, 1}, loc, is_base) : value;
    };
    if (args.size() == 1 && options.lang.standard >= LangOptions::CXX17 && !is_base)
      if (const Conversion c = conversionToValue(args[0], type); c || failed())
        return convert(c);
    if (args.size() == 1 && typeOf(args[0])->isRecord()) {
      // An explicit conversion function may give what the copy constructor takes.
      std::vector<Decl *> constructors;
      std::vector<Candidate> candidates;
      constructorsOf(*type->record, args.size(), /*with_explicit=*/true, constructors);
      addCandidates(constructors, NodeId::None, args, {}, true, candidates);
      const bool is_copy = std::all_of(candidates.begin(), candidates.end(), [](const Candidate &c) {
        return c.function->special != SpecialMember::None && c.conversions[0].kind == Conversion::User;
      });
      if (is_copy && !failed()) {
        const Conversion c = userConversion(args[0], type, /*with_explicit=*/true);
        if (c.is_ambiguous)
          fail(loc, "conversion from '" + print(typeOf(args[0])) + "' to '" + print(type) + "' is ambiguous");
        if (failed())
          return errorNode(loc);
        if (c && (candidates.empty() || is_base))
          return convert(c);
      }
    }
    if (type->record->is_aggregate && options.lang.standard >= LangOptions::CXX20) {
      // C++20: parentheses initialize members if no constructor fits.
      std::vector<Decl *> constructors;
      std::vector<Candidate> candidates;
      constructorsOf(*type->record, args.size(), /*with_explicit=*/true, constructors);
      addCandidates(constructors, NodeId::None, args, {}, true, candidates);
      if (candidates.empty() && !failed())
        return aggregateList(type, args, loc, false);
    }
    return constructFrom(type, args, /*with_explicit=*/true, loc);
  }
  if (args.size() != 1) {
    if (type->isArray() && options.lang.standard >= LangOptions::CXX20) {
      QualType array = type;
      return initializeArray(array, bracedList(args, loc), loc, /*checks_narrowing=*/false);
    }
    fail(loc, "excess elements in " +
                  std::string(type->isArray()    ? "array"
                              : type->isRecord() ? (type->record->is_union ? "union" : "struct")
                                                 : "scalar") +
                  " initializer");
    return errorNode(loc);
  }
  if (type->isArray()) {
    QualType array = type;
    const bool is_element = options.lang.standard >= LangOptions::CXX20 && !typeOf(args[0])->isArray();
    return initializeArray(array, is_element ? bracedList(args, loc) : args[0], loc, !is_element);
  }
  if (type->isBool() && typeOf(args[0])->kind != TypeKind::NullPtr)
    return contextualBool(args[0]);
  if (type->isBool())
    return constant(0, type, loc);
  if (typeOf(args[0])->isRecord()) {
    const Conversion c = userConversion(args[0], type, /*with_explicit=*/true);
    if (!c)
      return noConversion(args[0], type, "initializing", loc);
    return convertByFunction(args[0], c, type, loc);
  }
  return convertCopy(type, args[0], "initializing", loc);
}

//===----------------------------------------------------------------------===//
// Types that the initializer gives
//===----------------------------------------------------------------------===//

bool Parser::containsAuto(QualType t) {
  for (;;) {
    if (t->isAuto())
      return true;
    if (!t->isPointer() && !t->isReference() && !t->isArray() && !t->isFunction() && !t->isMemberPointer())
      return false;
    t = t.element();
  }
}

QualType Parser::replaceAuto(QualType t, QualType with) {
  if (!containsAuto(t))
    return t;
  if (t->isAuto())
    return types.qualified(with, t.quals());
  const QualType element = replaceAuto(t.element(), with);
  QualType result;
  switch (t->kind) {
  case TypeKind::Pointer:
    result = types.pointerTo(element);
    break;
  case TypeKind::LValueReference:
  case TypeKind::RValueReference:
    return types.referenceTo(element, !t->isLValueReference());
  case TypeKind::MemberPointer:
    result = types.memberPointerTo(element, t->params[0]);
    break;
  case TypeKind::Array:
    result = t->is_unbounded ? types.unboundedArrayOf(element) : types.arrayOf(element, t->count);
    break;
  default:
    result = types.method(types.function(element, t->params, t->has_prototype, t->is_variadic, t->is_noreturn),
                          t->method_quals, t->ref_qualifier, t.isNoexcept());
    break;
  }
  return result.with(t.quals());
}

// What auto stands for in `pattern` if the whole is `type`; null if they do not match.
static QualType matchAuto(TypeTable &types, QualType pattern, QualType type) {
  for (;;) {
    if (pattern->isAuto()) {
      // The array has the qualifiers of its elements.
      const unsigned quals = type.quals() & ~pattern.quals();
      return quals == type.quals() ? type : types.unqualified(type).with(quals);
    }
    if (pattern->kind != type->kind)
      return {};
    if (pattern->isFunction() && pattern->params.size() != type->params.size())
      return {};
    pattern = pattern.element(), type = type.element();
  }
}

// `with`: what "auto" in `type` stands for.
bool Parser::checkDeduced(QualType type, QualType with, SourceLoc loc) {
  while (!type->isAuto())
    type = type.element();
  const uint32_t token = type.raw()->isAuto() ? type.raw()->count : 0;
  if (!token || with->is_dependent || failed())
    return !failed();
  std::string text;
  {
    // The locals around it are visible in a constraint.
    ContextGuard guard(*this, &tokens[token], names, /*is_nested=*/true);
    if (checkTypeConstraint(with) || failed())
      return !failed();
    for (const Token *p = &tokens[token]; p != t; ++p)
      text += std::string(spellingOf(*p)) + (p->is(Tok::Comma) ? " " : "");
  }
  return complain(loc, "deduced type '" + print(with) + "' does not satisfy '" + text + "'");
}

QualType Parser::deduceAuto(QualType type, NodeId e, SourceLoc loc) {
  const QualType declared = type;
  const Decl *const v = initialized_variable;
  auto mismatch = [&] {
    if (!failed())
      fail(loc, "variable " + (v && v->name ? "'" + std::string(v->name->name) + "' " : std::string()) + "with type '" +
                    print(declared) + "' has incompatible initializer of type '" + print(typeOf(e)) + "'");
    return types.intType();
  };
  if (type->kind == TypeKind::DecltypeAuto) {
    if (node(e).is(NodeKind::BracedList))
      return mismatch();
    const QualType with = decltypeOf(e);
    checkDeduced(type, with, loc);
    return with;
  }
  if (node(e).is(NodeKind::OverloadSet)) {
    Function *f = onlyFunction(e);
    if (!f) {
      fail(loc, "reference to overloaded function could not be resolved");
      return types.intType();
    }
    e = functionValue(*f, node(e).extra, loc);
    if (failed())
      return types.intType();
  }
  QualType from = typeOf(e);
  if (from->isVoid() && !type->isAuto())
    return mismatch();
  QualType with;
  if (type->isReference()) {
    const QualType target = type.element();
    if (type->kind == TypeKind::RValueReference && target->isAuto() && !target.quals() && node(e).isLValue() &&
        !node(e).isXValue())
      with = types.referenceTo(from, false);
    else
      with = matchAuto(types, target, from);
  } else {
    if (from->isArray())
      from = types.pointerTo(types.qualified(from.element(), from.quals()));
    else if (from->isFunction())
      from = types.pointerTo(from);
    with = matchAuto(types, type.unqualified(), from.unqualified());
  }
  if (!with)
    return mismatch();
  checkDeduced(type, with, loc);
  return replaceAuto(type, with);
}

// The declarators of one declaration have to agree about auto.
void Parser::checkSameAuto(DeclSpec &spec, QualType declared, QualType type, const Identifier *name, SourceLoc loc) {
  const bool is_class = declared->kind == TypeKind::TemplateId;
  if (declared->isReference())
    declared = declared.element(), type = type.element();
  const QualType with = is_class ? type.unqualified() : matchAuto(types, declared.unqualified(), type.unqualified());
  if (!with || !name)
    return;
  if (spec.deduced && spec.deduced->canonical != with->canonical)
    return fail(loc, (is_class ? "template arguments deduced as '" : "'auto' deduced as '") + print(spec.deduced) +
                         "' in declaration of '" + std::string(spec.deduced_name->name) + "' and deduced as '" +
                         print(with) + "' in declaration of '" + std::string(name->name) + "'");
  spec.deduced = with, spec.deduced_name = name;
}

// Replaces auto, or the name of a template without arguments, by what the initializer says.
void Parser::deduceInitialized(QualType &type, std::span<const NodeId> args, bool is_list, InitKind kind,
                               SourceLoc loc) {
  if (type->kind == TypeKind::TemplateId) {
    type = deduceClass(static_cast<Template &>(*const_cast<Decl *>(type->decl)), args, is_list, kind, loc)
               .with(type.quals());
    return;
  }
  if (type->isArray() && type.element()->kind == TypeKind::TemplateId)
    return unsupported(loc, "array of a deduced class");
  if (args.size() != 1)
    return fail(loc, "initializer for variable with deduced type contains multiple expressions");
  NodeId e = args[0];
  if (is_list) {
    const std::vector<NodeId> items = listOf(e);
    if (kind == InitKind::Direct && items.size() == 1) {
      e = items[0];
    } else if (type.unqualified()->kind == TypeKind::Auto && !items.empty()) {
      QualType element;
      for (NodeId item : items) {
        const QualType own = deduceAuto(types.get(TypeKind::Auto), item, loc);
        if (failed())
          return;
        if (element && own->canonical != element->canonical)
          return fail(loc, "deduced conflicting types ('" + print(element) + "' vs '" + print(own) +
                               "') for initializer list element type");
        element = own;
      }
      type = initializerListOf(element, loc).with(type.quals());
      return;
    } else if (type->isReference() && type.element()->isAuto() && !items.empty()) {
      QualType element = deduceAuto(types.get(TypeKind::Auto), items[0], loc);
      if (!failed())
        type = replaceAuto(type, initializerListOf(element, loc));
      return;
    } else {
      return fail(loc, "cannot deduce actual type for variable with type 'auto' from initializer list");
    }
  }
  type = deduceAuto(type, e, loc);
}

// decltype(e), where names mean what they are declared as.
QualType Parser::decltypeOf(NodeId e) {
  const Node n = node(e);
  if (!(n.flags & Node::Paren)) {
    if (n.is(NodeKind::OverloadSet)) {
      Function *f = onlyFunction(e);
      if (!f) {
        fail(n.loc, "reference to overloaded function could not be resolved");
        return types.intType();
      }
      deduceResult(*f);
      return n.extra & AddressTaken ? typeOf(resolveName(e)) : f->type;
    }
    // A binding that is captured has the type that it has outside.
    if (isInLambda())
      if (const Node &m = n.is(NodeKind::Deref) && node(n.a).is(NodeKind::Load) ? node(node(n.a).a) : n;
          m.is(NodeKind::Member))
        for (const Capture &c : currentCaptures())
          if (c.field == m.decl && c.variable && c.variable->is_binding)
            return decltypeOf(nameBinding(*c.variable, n.loc));
    if (n.is(NodeKind::DeclRef) || n.is(NodeKind::Member))
      return n.is(NodeKind::Member) && !(n.flags & Node::Binding) ? n.decl->type : n.type;
    // The object of a reference.
    if (n.is(NodeKind::Deref) && node(n.a).is(NodeKind::Load) && typeOf(n.a)->isReference() &&
        (node(node(n.a).a).is(NodeKind::DeclRef) || node(node(n.a).a).is(NodeKind::Member))) {
      const Decl *d = node(node(n.a).a).decl;
      const bool is_hidden = d->kind == DeclKind::Variable && static_cast<const Variable *>(d)->is_tuple_element;
      return is_hidden ? typeOf(n.a).element() : typeOf(n.a);
    }
    // An element of an array.
    if (n.flags & Node::Binding)
      return n.type;
  } else if (!n.isXValue() && (const_lambda || isInLambda())) {
    // What would be captured has the type of the member.
    const bool is_reference = n.is(NodeKind::Deref) && node(n.a).is(NodeKind::Load) && typeOf(n.a)->isReference();
    const Node &named = is_reference ? node(node(n.a).a) : n;
    if (named.is(NodeKind::DeclRef) && named.decl->kind == DeclKind::Variable) {
      const auto &v = static_cast<const Variable &>(*named.decl);
      const bool is_automatic = v.function && (v.is_local || v.is_parameter);
      if (const_lambda && (is_automatic || std::ranges::count(const_lambda->own_variables, &v)))
        return types.referenceTo(typeInLambda(v, *const_lambda, true), false);
      if (is_automatic && v.function != function)
        return types.referenceTo(typeInContext(v, *this), false);
    }
  }
  if (n.isXValue())
    return types.referenceTo(n.type, true);
  if (n.isLValue() || n.type->isFunction())
    return types.referenceTo(n.type, false);
  return n.type;
}
