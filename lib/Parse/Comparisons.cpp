//===- Comparisons.cpp - <=> and comparisons with "= default" -------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

bool Parser::isDefaultedComparison(const Function &f) {
  switch (f.op) {
  case Tok::EqualEqual:
  case Tok::ExclaimEqual:
  case Tok::Less:
  case Tok::Greater:
  case Tok::LessEqual:
  case Tok::GreaterEqual:
  case Tok::Spaceship:
    return f.type->params.size() == (f.parent ? 1 : 2);
  default:
    return false;
  }
}

// A class of <compare>.
QualType Parser::orderingType(std::string_view name, SourceLoc loc) {
  QualifiedName q;
  if (Decl *d = find(global_names, specialName("std")); d && targetOf(d)->kind == DeclKind::Namespace)
    if (Decl *c = typeAmong(lookupInScopeOf(static_cast<NamespaceDecl *>(targetOf(d))->members, specialName(name))))
      if (c->kind == DeclKind::Record && completeRecord(static_cast<Record &>(*c))) {
        const auto &r = static_cast<Record &>(*c);
        if (r.fields.size() == 1 && r.fields[0]->type->isInteger() && sizeOf(r.type) == sizeOf(r.fields[0]->type) &&
            sizeOf(r.type) <= 8)
          return c->type;
        fail(loc, "standard library implementation of 'std::" + std::string(name) +
                      "' is not supported; the type does not have the expected form");
        return types.intType();
      }
  fail(loc, "cannot use builtin operator '<=>' because type 'std::" + std::string(name) +
                "' was not found; include <compare>");
  return types.intType();
}

// a <=> b of scalars.
NodeId Parser::threeWay(NodeId a, NodeId b, SourceLoc loc) {
  const bool has_arrays = typeOf(a)->isArray() && typeOf(b)->isArray();
  // The width of a bit-field counts for narrowing.
  const NodeId old_a = a, old_b = b;
  a = rvalue(a), b = rvalue(b);
  if (failed())
    return errorNode(loc);
  const QualType x = typeOf(a), y = typeOf(b);
  auto is_object_pointer = [](QualType t) { return t->isPointer() && !t.element()->isFunction(); };
  auto fits = [&] {
    if (has_arrays || x->isBool() != y->isBool())
      return false;
    if (x->isPointer() || y->isPointer())
      return is_object_pointer(x) && is_object_pointer(y) && compositePointer(a, b, loc);
    if (!x->isReal() || !y->isReal())
      return false;
    return x->isEnum() && y->isEnum() ? isSameUnqualified(x, y)
                                      : !(x->isEnum() || y->isEnum()) || (x->isInteger() && y->isInteger());
  };
  if (!fits()) {
    if (!failed())
      fail(loc, "invalid operands to binary expression ('" + print(x) + "' and '" + print(y) + "')");
    return errorNode(loc);
  }
  if (!x->isPointer() && !(x->isEnum() && y->isEnum())) {
    usualArithmetic(a, b);
    // Only from integers to floating-point numbers a value may change.
    if (!failed() && typeOf(a)->isInteger())
      checkNarrowing(old_a, typeOf(a)), checkNarrowing(old_b, typeOf(a));
  }
  if (failed())
    return errorNode(loc);
  const bool is_float = typeOf(a)->isFloat();
  const QualType type = orderingType(is_float ? "partial_ordering" : "strong_ordering", loc);
  if (failed())
    return errorNode(loc);
  NodeId n = add(NodeKind::ThreeWay, type, loc, a, b);
  if (is_float) {
    // The value that stands for unordered is one of the library.
    Decl *d = find(type->record->members, specialName("unordered"));
    __int128 value = 0;
    if (!d || d->kind != DeclKind::Variable || !orderingValue(static_cast<Variable &>(*d), value)) {
      fail(loc, "unknown definition of std::partial_ordering");
      return errorNode(loc);
    }
    node(n).extra = uint8_t(value);
  }
  return n;
}

// The number in a constant of an ordering type.
bool Parser::orderingValue(Variable &v, __int128 &value) {
  ensureInitializer(v);
  if (failed() || v.init == NodeId::None)
    return false;
  // The class has one number, which has to fit in a byte.
  ConstantObject *o = interpreter.constantVariable(v);
  if (!o || !o->size || o->size > 8)
    return false;
  uint64_t bits = 0;
  memcpy(&bits, o->bytes, o->size);
  const unsigned shift = 64 - 8 * o->size;
  value = int64_t(bits << shift) >> shift;
  return value == int8_t(value);
}

// [class.compare.default]: a defaulted comparison is a member or friend that takes two objects of the class.
void Parser::checkDefaultedComparison(const Function &f) {
  const std::string kind = f.op == Tok::EqualEqual || f.op == Tok::ExclaimEqual ? "equality comparison operator"
                           : f.op == Tok::Spaceship                             ? "three-way comparison operator"
                                                                                : "relational comparison operator";
  const std::span<const QualType> params = f.type->params;
  const bool is_member = f.parent && !f.is_static_member;
  if (f.parent && f.is_static_member && !f.hasExplicitObject())
    return fail(f.loc, "overloaded '" + nameOf(f) + "' cannot be a static member function");
  if (params.size() != (is_member ? 1 : 2) || f.type->is_variadic)
    return fail(f.loc, "defaulted " + kind + " has the wrong number of parameters");
  auto class_of = [](QualType p) {
    const QualType object = p->isReference() ? p.element() : p;
    return object->isRecord() ? object->record : nullptr;
  };
  const Record *const own = f.parent                          ? f.parent
                            : names->kind == DeclScope::Class ? static_cast<const Record *>(names->owner)
                                                              : class_of(params[0]);
  auto is_valid = [&](QualType p) {
    if (!own || class_of(p) != own)
      return false;
    return p->isReference() ? p->isLValueReference() && p.element().quals() == QualType::Const : !is_member;
  };
  if (!is_member && !f.parent && !isSame(params[0].unqualified(), params[1].unqualified()))
    return fail(f.loc, "parameters for defaulted " + kind + " must have the same type (found '" + print(params[0]) +
                           "' vs '" + print(params[1]) + "')");
  if (!is_valid(params.back())) {
    const std::string expected = own ? print(own->type) : "";
    return fail(f.loc, "invalid parameter type for " + std::string(own ? "" : "non-member ") + "defaulted " + kind +
                           "; found '" + print(params.back()) + "', expected " +
                           (own ? "'const " + expected + " &'" + (is_member ? "" : " or '" + expected + "'")
                                : "class or reference to a constant class"));
  }
  if (is_member) {
    if (f.type->ref_qualifier == 2)
      return fail(f.loc, "ref-qualifier '&&' is not allowed on a defaulted comparison operator");
    if (f.type->method_quals & QualType::Volatile)
      return fail(f.loc, "defaulted comparison function must not be volatile");
    if (!(f.type->method_quals & QualType::Const))
      return fail(f.loc, "defaulted member " + kind + " must be const-qualified");
  } else if (!f.parent && names->kind != DeclScope::Class &&
             !anyFriendOwner(&f, [&](const Record &r) { return &r == own; })) {
    fail(f.loc, kind + " is not a friend of '" + print(own->type) + "'");
  }
}

// Whether the parts have what the defaulted comparison needs; it is deleted otherwise.
bool Parser::comparesMembers(Function &f) {
  if (f.is_body_parsed || f.function_kind != FunctionKind::Operator)
    return true;
  Trial trial(*this);
  parseBodyOf(f);
  if (!trial.succeed() && !is_fatal)
    f.is_deleted = true;
  return !f.is_deleted;
}

// A defaulted <=> brings a defaulted == with it if the class says nothing about ==.
std::vector<Function *> Parser::declareImplicitEqual(Record &r, std::span<const Decl *const> friends) {
  const Identifier *const name = specialName("operator==");
  std::vector<Function *> found;
  auto visit = [&](const Decl *d) {
    if (d->kind != DeclKind::Function)
      return;
    auto &f = const_cast<Function &>(static_cast<const Function &>(*d));
    if (f.is_defaulted && f.function_kind == FunctionKind::Operator && f.op == Tok::Spaceship)
      found.push_back(&f);
  };
  if (find(r.members, name) ||
      std::any_of(friends.begin(), friends.end(), [&](const Decl *d) { return d->name == name; }))
    return {};
  for (const Decl *d = find(r.members, specialName("operator<=>")); d; d = d->next)
    visit(d);
  for (const Decl *d : friends)
    visit(d);
  std::vector<Function *> result;
  for (Function *ship : found) {
    Function *f = cloneFunction(*ship, ship->loc);
    if (f->parent)
      result.push_back(f);
    f->name = const_cast<Identifier *>(name);
    f->op = Tok::EqualEqual;
    f->is_implicit = true, f->has_deduced_result = false;
    const Access outer = std::exchange(access, ship->access);
    declare(f, *ship->scope);
    access = outer;
    setResultType(*f, types.get(TypeKind::Bool));
  }
  return result;
}

// Whether there is an operator that takes the operands, or a builtin one.
bool Parser::hasOperator(Tok op, NodeId a, NodeId b) {
  if (!typeOf(a)->isRecord() && !typeOf(b)->isRecord())
    return true;
  const NodeId args[] = {a, b};
  std::vector<Decl *> members, others;
  std::vector<Candidate> candidates;
  collectOperators(op, a, args, false, members, others);
  addCandidates(members, a, std::span(args).subspan(1), {}, false, candidates);
  addCandidates(others, NodeId::None, args, {}, false, candidates);
  addBuiltinCandidates(op, args, candidates);
  return !candidates.empty();
}

// The body of a comparison with "= default".
void Parser::compareMembers(Function &f, std::vector<NodeId> &statements) {
  const SourceLoc loc = f.loc;
  Record *r = f.parent;
  if (!r) {
    const QualType p = f.type->params[0];
    r = (p->isReference() ? p.element() : p)->record;
  }
  auto a = [&] { return f.this_param ? thisObject(loc) : nameVariable(*f.params[0], loc); };
  auto b = [&] { return nameVariable(*f.params.back(), loc); };
  if (f.op != Tok::EqualEqual && f.op != Tok::Spaceship) {
    // By way of == or <=>.
    std::vector<Decl *> found;
    NodeId value;
    if (f.op == Tok::ExclaimEqual) {
      value = unaryCXX(Tok::Exclaim, binaryOperator(Tok::EqualEqual, a(), b(), loc), loc);
    } else {
      value = binaryOperator(Tok::Spaceship, a(), b(), loc);
      if (!failed())
        value = binaryOperator(f.op, value, constant(0, types.intType(), loc), loc);
    }
    if (!failed())
      statements.push_back(returnValue(value, loc));
    return;
  }
  // Each pair of parts, elements of arrays one by one.
  std::vector<std::pair<NodeId, NodeId>> parts;
  auto add_part = [&](auto &self, NodeId x, NodeId y) -> void {
    if (!typeOf(x)->isArray()) {
      parts.push_back({x, y});
      return;
    }
    for (uint64_t i = 0; i != typeOf(x)->count && !failed(); ++i)
      self(self, subscript(x, constant(i, types.sizeType(), loc), loc),
           subscript(y, constant(i, types.sizeType(), loc), loc));
  };
  for (const BaseClass &base : r->bases)
    parts.push_back({toPart(a(), *base.record, base.is_virtual, loc), toPart(b(), *base.record, base.is_virtual, loc)});
  for (const Field *field : r->fields)
    if (field->name)
      add_part(add_part, memberOf(a(), *field, loc), memberOf(b(), *field, loc));
  if (f.op == Tok::EqualEqual) {
    NodeId all = NodeId::None;
    for (auto [x, y] : parts) {
      if (failed())
        return;
      NodeId equal = contextualBool(binaryOperator(Tok::EqualEqual, x, y, loc));
      all = all == NodeId::None ? equal : logical(NodeKind::LogicalAnd, all, equal, loc);
    }
    if (all == NodeId::None)
      all = constant(1, types.get(TypeKind::Bool), loc);
    if (!failed())
      statements.push_back(statement(NodeKind::Return, loc, all));
    return;
  }
  QualType result = f.type.element();
  const bool is_deduced = containsAuto(result);
  if (is_deduced) {
    // The weakest of the parts.
    int weakest = 0;
    for (auto [x, y] : parts) {
      const QualType type = typeOf(binaryOperator(Tok::Spaceship, x, y, loc));
      if (failed())
        return;
      const std::string_view name = type->isRecord() && type->record->name ? type->record->name->name : "";
      weakest = std::max(weakest, name == "strong_ordering"    ? 0
                                  : name == "weak_ordering"    ? 1
                                  : name == "partial_ordering" ? 2
                                                               : 3);
    }
    if (weakest == 3)
      return fail(loc, "defaulted '<=>' of parts whose comparison has no ordering type");
    result = orderingType(weakest == 0 ? "strong_ordering" : weakest == 1 ? "weak_ordering" : "partial_ordering", loc);
    setResultType(f, result);
  }
  auto return_constant = [&](std::string_view name) {
    Decl *d = result->isRecord() ? find(result->record->members, specialName(name)) : nullptr;
    if (d && d->kind == DeclKind::Variable)
      return statement(NodeKind::Return, loc, returnedCopy(result, static_cast<Variable &>(*d), loc));
    fail(loc, "invalid result type of a defaulted '<=>'");
    return errorNode(loc);
  };
  for (auto [x, y] : parts) {
    if (failed())
      return;
    std::vector<NodeId> inner;
    if (!is_deduced && !hasOperator(Tok::Spaceship, x, y)) {
      // [class.spaceship]: by way of == and <.
      if (failed())
        return;
      const NodeId equal = contextualBool(binaryOperator(Tok::EqualEqual, x, y, loc));
      const NodeId less = failed() ? equal : contextualBool(binaryOperator(Tok::Less, x, y, loc));
      if (failed())
        return;
      inner.push_back(statement(NodeKind::If, loc, less, return_constant("less")));
      if (!failed() && find(result->record->members, specialName("unordered"))) {
        const NodeId greater = contextualBool(binaryOperator(Tok::Less, y, x, loc));
        if (!failed())
          inner.push_back(statement(NodeKind::If, loc, greater, return_constant("greater")));
        if (!failed())
          inner.push_back(return_constant("unordered"));
      } else if (!failed()) {
        inner.push_back(return_constant("greater"));
      }
      if (failed())
        return;
      const NodeId differs = unaryCXX(Tok::Exclaim, equal, loc);
      statements.push_back(statement(NodeKind::If, loc, differs, block(inner, 0, loc)));
      continue;
    }
    Variable *v =
        declareHidden(result, staticCast(binaryOperator(Tok::Spaceship, x, y, loc), result, loc, false), loc, inner);
    if (failed())
      return;
    NodeId differs =
        contextualBool(binaryOperator(Tok::ExclaimEqual, reference(v, loc), constant(0, types.intType(), loc), loc));
    NodeId stop = statement(NodeKind::Return, loc, returnedCopy(result, *v, loc));
    inner.push_back(statement(NodeKind::If, loc, differs, stop));
    statements.push_back(block(inner, 0, loc));
  }
  if (failed())
    return;
  const std::string_view name = result->isRecord() && result->record->name ? result->record->name->name : "";
  if (name == "strong_ordering" || name == "weak_ordering" || name == "partial_ordering") {
    statements.push_back(return_constant(name == "strong_ordering" ? "equal" : "equivalent"));
    return;
  }
  const QualType strong = orderingType("strong_ordering", loc);
  Decl *equal = failed() ? nullptr : find(strong->record->members, specialName("equal"));
  if (!equal || equal->kind != DeclKind::Variable)
    return fail(loc, "invalid result type of a defaulted '<=>'");
  statements.push_back(
      returnValue(staticCast(nameVariable(static_cast<Variable &>(*equal), loc), result, loc, false), loc));
}

NodeId Parser::returnedCopy(QualType type, Variable &v, SourceLoc loc) {
  return convertCopy(type, nameVariable(v, loc), "returning", loc);
}
