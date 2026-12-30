//===- Overload.cpp - Implicit conversions and overload resolution --------===//
#include "Parse/Parser.h"
#include <iterator>

namespace lamvil::hir {
//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

bool Parser::isSame(QualType a, QualType b) { return a->canonical == b->canonical && a.quals() == b.quals(); }
bool Parser::isSameUnqualified(QualType a, QualType b) {
  return types.unqualified(a)->canonical == types.unqualified(b)->canonical;
}

// Whether they differ only in qualifiers, at any level.
bool Parser::isSimilar(QualType a, QualType b) {
  if (a->canonical == b->canonical)
    return true;
  if (a->kind != b->kind)
    return false;
  switch (a->kind) {
  case TypeKind::Pointer:
    return isSimilar(a.element(), b.element());
  case TypeKind::MemberPointer:
    return a->params[0]->canonical == b->params[0]->canonical && isSimilar(a.element(), b.element());
  case TypeKind::Array:
    return (a->is_unbounded || b->is_unbounded || a->count == b->count) && isSimilar(a.element(), b.element());
  default:
    return false;
  }
}

static unsigned topQuals(QualType t) {
  while (t->isArray())
    t = t.element();
  return t.quals() & ~QualType::Restrict;
}

// Whether a pointer to `from` converts to one to `to` by adding qualifiers. Both are similar.
bool Parser::addsQualifiers(QualType from, QualType to) {
  bool is_const_above = true;
  for (;;) {
    const unsigned a = topQuals(from), b = topQuals(to);
    if (a & ~b || (a != b && !is_const_above))
      return false;
    is_const_above &= bool(b & QualType::Const);
    while (from->isArray() && to->isArray()) {
      // A pointer to an array of unknown bound may point to one of a known bound, but not the other way.
      if (from->is_unbounded && !to->is_unbounded)
        return false;
      from = from.element(), to = to.element();
    }
    if ((!from->isPointer() && !from->isMemberPointer()) || from->kind != to->kind)
      return from->canonical == to->canonical;
    from = from.element(), to = to.element();
  }
}

bool Parser::isBaseOf(QualType base, QualType derived) {
  if (!base->isRecord() || !derived->isRecord() || base->canonical == derived->canonical)
    return false;
  completeRecord(*derived->record);
  return isDerivedFrom(*derived->record, *base->record);
}

//===----------------------------------------------------------------------===//
// Bases
//===----------------------------------------------------------------------===//

NodeId Parser::toBase(NodeId object, const Record &base, SourceLoc loc) {
  const Record &from = *typeOf(object)->record;
  if (&from == &base)
    return object;
  SmallVector<uint32_t> path;
  const unsigned count = findBasePath(from, base, path);
  if (count != 1) {
    fail(loc, count ? "ambiguous conversion from derived class '" + print(from.type) + "' to base class '" +
                          print(base.type) + "'"
                    : "'" + print(base.type) + "' is no base of '" + print(from.type) + "'");
    return object;
  }
  return followPath(object, path, loc);
}

NodeId Parser::followPath(NodeId object, std::span<const uint32_t> path, SourceLoc loc) {
  for (uint32_t i : path) {
    const Record *next_record = typeOf(object)->record->bases[i].record;
    NodeId r = add(NodeKind::ToBase, next_record->type.with(typeOf(object).quals()), loc, object, NodeId(i));
    node(r).flags = node(object).flags & (Node::LValue | Node::XValue);
    object = r;
  }
  return object;
}

// A direct base or the virtual one, even if a conversion to the class is ambiguous.
NodeId Parser::toPart(NodeId object, const Record &base, bool is_virtual, SourceLoc loc) {
  SmallVector<uint32_t> path;
  auto find = [&](auto &self, const Record &r) -> bool {
    for (uint32_t i = 0; i != r.bases.size(); ++i) {
      path.push_back(i);
      const BaseClass &b = r.bases[i];
      if ((b.record == &base && b.is_virtual == is_virtual) || (is_virtual && self(self, *b.record)))
        return true;
      path.pop_back();
    }
    return false;
  };
  find(find, *typeOf(object)->record);
  return followPath(object, path, loc);
}

NodeId Parser::toDerived(NodeId object, const Record &derived, SourceLoc loc) {
  const Record &base = *typeOf(object)->record;
  if (&derived == &base)
    return object;
  SmallVector<uint32_t> path;
  if (findBasePath(derived, base, path) != 1) {
    fail(loc, "ambiguous cast from base '" + print(base.type) + "' to derived '" + print(derived.type) + "'");
    return object;
  }
  std::vector<const Record *> records{&derived};
  for (uint32_t i : path) {
    if (records.back()->bases[i].is_virtual) {
      fail(loc, "cannot cast '" + print(base.type) + "' to '" + print(derived.type) + "' via virtual base");
      return object;
    }
    records.push_back(records.back()->bases[i].record);
  }
  for (size_t i = path.size(); i--;) {
    NodeId r = add(NodeKind::ToDerived, records[i]->type.with(typeOf(object).quals()), loc, object, NodeId(path[i]));
    node(r).flags = node(object).flags & (Node::LValue | Node::XValue);
    object = r;
  }
  return object;
}

// The address of the object that `convert` makes of what the pointer points to; null stays null.
template <class Fn> NodeId Parser::adjustPointer(NodeId pointer, QualType type, SourceLoc loc, Fn convert) {
  if (isIntConst(pointer) && !node(pointer).int_value)
    return cast(pointer, type);
  // This is never null, and neither is the address of an object.
  const Node &n = node(pointer);
  const bool is_known = n.is(NodeKind::AddressOf) || (n.is(NodeKind::Load) && node(n.a).is(NodeKind::DeclRef) &&
                                                      function && node(n.a).decl == function->this_param);
  if (is_known) {
    NodeId object = convert(dereference(pointer, loc));
    return failed() ? pointer : cast(addressOfObject(object, loc), type);
  }
  NodeId value = opaque(typeOf(pointer), loc);
  NodeId object = convert(dereference(value, loc));
  if (failed())
    return pointer;
  NodeId address = cast(addressOfObject(object, loc), type);
  return add(NodeKind::AdjustPointer, type.unqualified(), loc, pointer, NodeId::None, address, value);
}

NodeId Parser::pointerToBase(NodeId pointer, QualType type, SourceLoc loc) {
  return adjustPointer(pointer, type, loc, [&](NodeId object) { return toBase(object, *type.element()->record, loc); });
}

NodeId Parser::pointerToDerived(NodeId pointer, QualType type, SourceLoc loc) {
  completeRecord(*type.element()->record);
  return adjustPointer(pointer, type, loc,
                       [&](NodeId object) { return toDerived(object, *type.element()->record, loc); });
}

//===----------------------------------------------------------------------===//
// Standard conversions
//===----------------------------------------------------------------------===//

// The function of an overloaded name that has the type, for its address.
// `is_any_class`: the class of a pointer to member does not matter, a cast changes it.
Function *Parser::functionOfType(NodeId e, QualType type, bool is_any_class) {
  const QualType class_type = type->isMemberPointer() ? type->params[0] : QualType();
  if (type->isPointer() || type->isReference() || type->isMemberPointer())
    type = type.element();
  if (!type->isFunction())
    return nullptr;
  // A pointer to a member of the class or of one of its bases takes non-static ones, everything else takes the others.
  auto fits = [&](const Function &f) {
    const bool is_member = f.parent && !f.is_static_member;
    if (!class_type || !is_member)
      return !class_type && !is_member;
    return is_any_class || f.parent->type->canonical == class_type->canonical ||
           (class_type->isRecord() && isBaseOf(f.parent->type, class_type));
  };
  const Node n = node(e);
  std::span<const TemplateArg> args;
  if (uint32_t(n.b))
    args = body->template_args[uint32_t(n.b) - 1];
  std::vector<Decl *> found;
  collectOverloads(const_cast<Decl *>(n.decl), found);
  const QualType wanted = types.withoutNoexcept(type);
  Function *match = nullptr;
  for (Decl *d : found)
    if (d->kind == DeclKind::Function && args.empty()) {
      auto *f = static_cast<Function *>(d);
      if (!fits(*f))
        continue;
      deduceResult(*f);
      if (types.withoutNoexcept(f->type)->canonical == wanted->canonical &&
          (!type.isNoexcept() || !types.has_noexcept_types || isNoexcept(*f)) && satisfiesConstraints(*f) &&
          (!match || compareConstraints(*f, *match) > 0))
        match = f;
    }
  if (match)
    return match;
  std::vector<Function *> instances;
  for (Decl *d : found)
    if (d->kind == DeclKind::Template)
      if (Function *f = deduceFromType(static_cast<Template &>(*d), args, wanted); f && fits(*f))
        instances.push_back(f);
  if (instances.empty())
    return nullptr;
  Function *best = instances[0];
  for (Function *f : instances)
    if (f != best && isMoreSpecialized(*f->instance->from, *best->instance->from))
      best = f;
  return best;
}

// Whether `f` is better than all others of its type that the name `e` stands for.
bool Parser::checkAddress(const Function &f, NodeId e, SourceLoc loc) {
  std::vector<Decl *> found;
  collectOverloads(const_cast<Decl *>(node(e).decl), found);
  if (f.instance || f.parent)
    return true;
  for (const Decl *d : found)
    if (d != &f && d->kind == DeclKind::Function &&
        isSame(types.withoutNoexcept(d->type), types.withoutNoexcept(f.type)))
      if (const auto &g = static_cast<const Function &>(*d);
          !g.instance && !g.requires_token && !f.requires_token && !(g.is_extern_c && f.is_extern_c))
        return complain(loc, "address of overloaded function '" + nameOf(f) + "' is ambiguous");
  return true;
}

// The only function of an overloaded name, if there is one.
Function *Parser::onlyFunction(NodeId e) {
  const Node n = node(e);
  std::vector<Decl *> found;
  collectOverloads(const_cast<Decl *>(n.decl), found);
  std::span<const TemplateArg> args;
  if (uint32_t(n.b))
    args = body->template_args[uint32_t(n.b) - 1];
  Function *only = nullptr;
  for (Decl *d : found) {
    Function *f = nullptr;
    if (d->kind == DeclKind::Function && !uint32_t(n.b))
      f = static_cast<Function *>(d);
    else if (d->kind == DeclKind::Template && uint32_t(n.b))
      f = specialize(static_cast<Template &>(*d), args);
    if (!f || (f != only && !satisfiesConstraints(*f)))
      continue;
    const int order = only ? compareConstraints(*f, *only) : 1;
    if (!order)
      return nullptr;
    if (order > 0)
      only = f;
  }
  return only;
}

StandardConversion Parser::standardConversion(NodeId e, QualType to) {
  const Node n = node(e);
  QualType from = n.type;
  StandardConversion c;
  c.to = to = to.unqualified();
  auto exact = [&] {
    c.rank = StandardConversion::Exact;
    c.from = from;
    return c;
  };
  if (from->kind == TypeKind::Overload) {
    const Function *f = to->isBool() ? onlyFunction(e) : functionOfType(e, to);
    if (!f)
      return c;
    from =
        f->parent && !f->is_static_member ? types.memberPointerTo(f->type, f->parent->type) : types.pointerTo(f->type);
  }
  if (from->kind == TypeKind::BracedList || from->kind == TypeKind::Dependent)
    return c;
  if (from->isArray())
    from = types.pointerTo(types.qualified(from.element(), from.quals()));
  else if (from->isFunction())
    from = types.pointerTo(from);
  from = from.unqualified();
  if (from->kind == TypeKind::Atomic && to->kind != TypeKind::Atomic)
    from = from.element();
  c.from = from;
  if (from->canonical == to->canonical)
    return exact();
  auto conversion = [&] {
    c.rank = StandardConversion::Conversion;
    return c;
  };
  if (from->isRecord()) {
    if (isBaseOf(to, from)) {
      c.is_derived_to_base = true;
      return conversion();
    }
    return c;
  }
  const bool is_scoped = from->isEnum() && from->enumeration->is_scoped;
  if (to->isBool()) {
    if (is_scoped)
      return c;
    if (from->isPointer() || from->isMemberPointer()) {
      c.is_to_bool = true;
      return conversion();
    }
    return from->isArithmetic() ? conversion() : c;
  }
  if (to->isArithmetic() && !to->isEnum()) {
    if (!from->isArithmetic() || is_scoped)
      return c;
    if (from->isInteger() && to->isInteger()) {
      const QualType promoted = promotedType(e);
      const bool is_promotable = from->isEnum() || from->kind < TypeKind::Int || promoted->canonical != from->canonical;
      if (is_promotable &&
          (promoted->canonical == to->canonical || (from->isEnum() && from->enumeration->is_fixed &&
                                                    from->enumeration->underlying->canonical == to->canonical))) {
        c.rank = StandardConversion::Promotion;
        c.is_to_underlying = from->isEnum() && promoted->canonical != to->canonical;
        return c;
      }
    } else if (from->kind == TypeKind::Float && to->kind == TypeKind::Double) {
      c.rank = StandardConversion::Promotion;
      return c;
    }
    if (from->isComplex() != to->isComplex()) {
      c.rank = StandardConversion::ComplexToReal;
      return c;
    }
    return conversion();
  }
  if (to->isVector() && to->is_ext && from->isArithmetic())
    return conversion();
  if (to->isVector() && to->is_ext && from->isVector() && from->is_ext)
    return c;
  if (to->isVector())
    return from->isVector() && sizeOf(from) == sizeOf(to) ? conversion() : c;
  if (to->kind == TypeKind::NullPtr)
    return isNullConstant(e) ? conversion() : c;
  if (to->isPointer()) {
    if (from->kind == TypeKind::NullPtr || (from->isInteger() && isNullConstant(e)))
      return conversion();
    if (!from->isPointer())
      return c;
    const QualType a = from.element(), b = to.element();
    if (isSimilar(a, b)) {
      // As in C++98: a string literal can still become a "char *".
      c.is_deprecated = n.is(NodeKind::String) && !topQuals(b) &&
                        (b->kind == TypeKind::Char || b->kind == TypeKind::WChar) &&
                        !body->strings[uint32_t(n.a)].is_utf8;
      return c.is_deprecated || addsQualifiers(a, b) ? exact() : c;
    }
    if (a->isFunction() && b->isFunction())
      return types.withoutNoexcept(a)->canonical == b->canonical ? exact() : c;
    if (topQuals(a) & ~topQuals(b))
      return c;
    if (b->isVoid()) {
      c.is_to_void = true;
      return a->isFunction() ? c : conversion();
    }
    if (isBaseOf(b, a)) {
      c.is_derived_to_base = true;
      return conversion();
    }
    return c;
  }
  if (to->isMemberPointer()) {
    if (from->kind == TypeKind::NullPtr || (from->isInteger() && isNullConstant(e)))
      return conversion();
    if (!from->isMemberPointer())
      return c;
    QualType a = from.element(), b = to.element();
    if (a->isFunction() && b->isFunction()
            ? types.withoutNoexcept(a)->canonical != b->canonical && a->canonical != b->canonical
            : !isSimilar(a, b) || !addsQualifiers(a, b))
      return c;
    if (from->params[0]->canonical == to->params[0]->canonical)
      return exact();
    if (isBaseOf(from->params[0], to->params[0])) {
      c.is_derived_to_base = true;
      return conversion();
    }
    return c;
  }
  return c;
}

//===----------------------------------------------------------------------===//
// References and conversions by functions
//===----------------------------------------------------------------------===//

bool Parser::isReferenceRelated(QualType to, QualType from) {
  return isSimilar(to, from) || isBaseOf(to, from) ||
         (to->isFunction() && from->isFunction() && types.withoutNoexcept(from)->canonical == to->canonical);
}

bool Parser::isReferenceCompatible(QualType to, QualType from) {
  if (isSimilar(to, from))
    return addsQualifiers(from, to);
  return isReferenceRelated(to, from) && !(topQuals(from) & ~topQuals(to));
}

// The constructors that take one argument, or the conversion functions of the class of `e`.
void Parser::collectConversions(const Record &r, std::vector<Decl *> &found) {
  // With the class that says it, also in a using-declaration.
  struct Entry {
    Decl *function;
    const Record *owner;
    bool is_own;
  };
  std::vector<Entry> all;
  auto visit = [&](auto &self, const Record &c) -> void {
    for (Decl *d = find(c.members, specialName("operator type")); d; d = d->next)
      if (Decl *f = targetOf(d);
          std::ranges::none_of(all, [&](const Entry &e) { return e.function == f && e.owner == &c; }))
        all.push_back({f, &c, f == d});
    for (const BaseClass &b : c.bases)
      self(self, *b.record);
  };
  visit(visit, r);
  auto type_of = [](Decl *d) {
    return (d->kind == DeclKind::Template ? static_cast<Template *>(d)->function : d)->type.element();
  };
  for (auto [f, owner, is_own] : all) {
    // One of a derived class with the same type hides it, also one that a using-declaration names.
    const bool is_hidden = std::ranges::any_of(all, [&](const Entry &o) {
      return (o.owner != owner || (o.is_own && !is_own)) && o.function->kind == f->kind &&
             isSame(type_of(o.function), type_of(f)) && (o.owner == owner || isDerivedFrom(*o.owner, *owner));
    });
    if (!is_hidden && std::ranges::find(found, f) == found.end())
      found.push_back(f);
  }
}

// What "operator T" names in a class: a function before one of a template.
Decl *Parser::findConversion(const Record &r, QualType to) {
  std::vector<Decl *> all;
  collectConversions(r, all);
  Decl *first = nullptr;
  auto add_to_list = [&](Decl *f) {
    auto *u = create<UsingDecl>(DeclKind::Using, f->loc, f->name, {});
    u->target = f, u->is_single = true, u->next = first;
    first = u;
  };
  for (Decl *d : all)
    if (d->kind == DeclKind::Function && isSame(d->type.element(), to))
      add_to_list(d);
  for (Decl *d : all)
    if (!first && d->kind == DeclKind::Template)
      if (Function *f = deduceConversion(static_cast<Template &>(*d), to); f && isSame(f->type.element(), to))
        add_to_list(f);
  return first;
}

// `to`: without a reference, or a reference that can bind to the result directly.
Conversion Parser::userConversion(NodeId e, QualType to, bool with_explicit) {
  Conversion result;
  const Node n = node(e);
  std::vector<Candidate> candidates;
  const QualType target = to->isReference() ? to.element() : to;
  if (!to->isReference() && to->isRecord() && completeRecord(*to->record)) {
    std::vector<NodeId> args;
    if (n.is(NodeKind::BracedList))
      args.assign(body->list(n).begin(), body->list(n).end());
    else
      args.push_back(e);
    std::vector<Decl *> constructors;
    constructorsOf(*to->record, args.size(), with_explicit, constructors);
    // The copy of a value that was made by another conversion takes no further one.
    const bool was_nested = std::exchange(is_nested_conversion, true);
    addCandidates(constructors, NodeId::None, args, {}, with_explicit, candidates);
    is_nested_conversion = was_nested;
    for (Candidate &c : candidates)
      c.is_direct = with_explicit;
  }
  if (n.type->isRecord() && completeRecord(*n.type->record)) {
    std::vector<Decl *> functions;
    collectConversions(*n.type->record, functions);
    if (n.type->record->is_lambda && n.type->record->call_template && n.type->record->has_conversions)
      if (Function *f = genericLambdaConversion(*n.type->record, target))
        functions.push_back(f);
    for (Decl *d : functions) {
      Function *f;
      // An explicit one is no candidate, so nothing in it may be an error.
      if (d->kind == DeclKind::Template && static_cast<Template *>(d)->function->is_explicit && !with_explicit)
        continue;
      if (d->kind == DeclKind::Template)
        f = deduceConversion(static_cast<Template &>(*d), to);
      else
        f = static_cast<Function *>(d);
      if (!f || failed() || (f->is_explicit && !with_explicit) || !satisfiesConstraints(*f))
        continue;
      deduceResult(*f);
      const QualType type = f->type.element();
      const QualType value = type->isReference() ? type.element() : type;
      Candidate c{.function = f};
      if (to->isReference()) {
        const bool gives_lvalue = type->isLValueReference() || value->isFunction();
        if (!isReferenceCompatible(target, value) || (to->isLValueReference() && !gives_lvalue) ||
            (!to->isLValueReference() && gives_lvalue && !value->isFunction()))
          continue;
        c.result = {.rank = isSimilar(target, value) ? StandardConversion::Exact : StandardConversion::Conversion,
                    .is_reference = true,
                    .is_rvalue_reference = !to->isLValueReference(),
                    .from = value,
                    .to = target};
        c.result.is_derived_to_base = !isSimilar(target, value);
      } else {
        NodeId v = opaque(value, n.loc);
        if (type->isReference() || value->isArray() || value->isFunction())
          node(v).flags |= Node::LValue, node(v).type = value;
        c.result = standardConversion(v, to);
        if (!c.result)
          continue;
        if (with_explicit && f->is_explicit && !isSame(c.result.from, to.unqualified()) && !to->isBool() &&
            c.result.rank != StandardConversion::Exact)
          continue;
      }
      Conversion object = objectConversion(e, *f);
      if (!object)
        continue;
      c.conversions.push_back(object);
      candidates.push_back(std::move(c));
    }
  }
  if (candidates.empty())
    return result;
  bool is_ambiguous = false;
  const Candidate *best = bestCandidate(candidates, is_ambiguous);
  result.kind = Conversion::User;
  result.is_ambiguous = !best;
  if (best) {
    result.function = best->function;
    result.standard = best->result;
    if (!result.standard)
      result.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
  }
  return result;
}

// Of the object that a member function is called on.
Conversion Parser::objectConversion(NodeId object, const Function &f) {
  Conversion c;
  if (f.function_kind == FunctionKind::Conversion && f.hasExplicitObject()) {
    // Not by the same function.
    const bool outer = std::exchange(is_nested_conversion, true);
    c = conversionTo(object, f.type->params[0]);
    is_nested_conversion = outer;
    return c;
  }
  if (f.is_static_member || !f.parent || f.function_kind == FunctionKind::Constructor) {
    c.kind = Conversion::Standard;
    c.standard = {.rank = StandardConversion::Exact};
    c.standard.is_plain_object = true;
    return c;
  }
  const Node &n = node(object);
  const QualType from = n.type;
  QualType to = objectOf(f);
  if (!from->isRecord() || (from.quals() & ~to.quals() & ~unsigned(QualType::Restrict)))
    return c;
  bool is_same = from->record == f.parent;
  if (!is_same && !isDerivedFrom(*from->record, *f.parent))
    return c;
  // [over.match.funcs]/4: a conversion function counts as a member of the class of the object.
  if (f.function_kind == FunctionKind::Conversion)
    is_same = true, to = types.qualified(from.unqualified(), to.quals());
  const bool is_rvalue = !n.isLValue() || n.isXValue();
  if ((f.type->ref_qualifier == 2 && !is_rvalue) ||
      (f.type->ref_qualifier == 1 && is_rvalue && f.type->method_quals != QualType::Const))
    return c;
  c.kind = Conversion::Standard;
  c.standard = {.rank = is_same ? StandardConversion::Exact : StandardConversion::Conversion,
                .is_derived_to_base = !is_same,
                .is_reference = true,
                .is_rvalue_reference = f.type->ref_qualifier == 2,
                .binds_rvalue = is_rvalue,
                .is_plain_object = !f.type->ref_qualifier,
                .from = from,
                .to = to};
  return c;
}

// An array of characters from a literal in braces, and such.
bool Parser::isStringForArray(QualType type, NodeId e) {
  const Node n = node(e);
  if (!type->isArray() || !n.is(NodeKind::String) || !type.element()->isInteger())
    return false;
  const QualType a = types.unqualified(type.element()), b = types.unqualified(n.type.element());
  return a->canonical == b->canonical ||
         (b->kind == TypeKind::Char && sizeOf(a) == 1 && a->isBuiltinInteger() && !a->isBool() &&
          a->kind != TypeKind::Char8) ||
         (b->kind == TypeKind::Char8 && (a->kind == TypeKind::Char || a->kind == TypeKind::UChar));
}

Conversion Parser::listConversion(NodeId list, QualType to) {
  Conversion c;
  const std::vector<NodeId> items = listOf(list);
  if (to->isReference()) {
    const QualType target = to.element();
    if (to->isLValueReference() && topQuals(target) != QualType::Const) {
      // {x} binds as x does.
      return items.size() == 1 ? conversionTo(items[0], to) : c;
    }
    if (items.size() == 1 && !node(items[0]).is(NodeKind::BracedList) && !node(items[0]).is(NodeKind::Designator) &&
        typeOf(items[0])->kind != TypeKind::Overload && isReferenceRelated(target, typeOf(items[0])))
      return conversionTo(items[0], to);
    c = listConversion(list, types.unqualified(target));
    if (c)
      c.standard.is_reference = true, c.standard.is_rvalue_reference = !to->isLValueReference(),
      c.standard.binds_rvalue = true, c.standard.to = target;
    return c;
  }
  if (!to->isArray() && !(to->isRecord() && completeRecord(*to->record) && to->record->is_aggregate) &&
      std::ranges::any_of(items, [&](NodeId i) { return node(i).is(NodeKind::Designator); }))
    return c;
  auto standard = [&](StandardConversion::Rank rank) {
    c.kind = Conversion::Standard;
    c.standard = {.rank = rank, .from = to, .to = to};
    return c;
  };
  auto worst_of = [&](QualType element) {
    Conversion worst = standard(StandardConversion::Exact);
    for (NodeId item : items) {
      Conversion i = conversionTo(item, element);
      if (!i)
        return i;
      i.is_initializer_list = false;
      if (compareConversions(worst, i) > 0)
        worst = i;
    }
    return worst;
  };
  if (QualType element = initializerListElement(to)) {
    c = worst_of(element);
    c.is_initializer_list = bool(c);
    return c;
  }
  if (to->isArray()) {
    if (items.size() == 1 && isStringForArray(to, items[0]))
      return standard(StandardConversion::Exact);
    if (!to->is_unbounded && items.size() > to->count)
      return c;
    c = worst_of(to.element());
    c.array = to, c.num_elements = to->is_unbounded ? items.size() : to->count;
    return c;
  }
  if (to->isRecord()) {
    if (!completeRecord(*to->record))
      return c;
    if (items.size() == 1 && !node(items[0]).is(NodeKind::BracedList) && typeOf(items[0])->isRecord() &&
        (typeOf(items[0])->record == to->record || isBaseOf(to, typeOf(items[0]))))
      return conversionTo(items[0], to);
    if (to->record->is_aggregate) {
      if (!canInitializeAggregate(to, items))
        return c;
      c.kind = Conversion::User;
      c.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
      return c;
    }
    if (const Function *f =
            items.empty() ? selectSpecial(*to->record, SpecialMember::DefaultConstructor, false) : nullptr;
        f && f->is_explicit)
      return c;
    if (items.empty() && to->record->has_trivial_default_constructor) {
      c.kind = Conversion::User;
      c.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
      return c;
    }
    bool is_ambiguous = false;
    Function *f = listConstructor(*to->record, list, /*with_explicit=*/false, is_ambiguous);
    if (!f && !is_ambiguous)
      return c;
    c.kind = Conversion::User;
    c.function = f;
    c.is_ambiguous = is_ambiguous;
    c.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
    return c;
  }
  if (items.empty())
    return standard(StandardConversion::Exact);
  if (items.size() == 1 && !node(items[0]).is(NodeKind::BracedList))
    return conversionTo(items[0], to);
  return c;
}

// The implicit conversion of an argument to the type of a parameter.
Conversion Parser::conversionTo(NodeId e, QualType to) {
  Conversion c;
  const Node n = node(e);
  if (n.is(NodeKind::BracedList))
    return listConversion(e, to);
  if (n.is(NodeKind::Designator))
    return conversionTo(n.a, to);
  if (!to->isReference()) {
    const QualType value = to.unqualified();
    if (value->isVoid() || n.type->isVoid())
      return c;
    if (value->isRecord() && n.type->isRecord()) {
      if (value->record == n.type->record) {
        c.kind = Conversion::Standard;
        c.standard = {.rank = StandardConversion::Exact, .from = value, .to = value};
        return c;
      }
      if (isBaseOf(value, n.type)) {
        c.kind = Conversion::Standard;
        c.standard = {.rank = StandardConversion::Conversion, .is_derived_to_base = true, .from = n.type, .to = value};
        return c;
      }
    }
    c.standard = standardConversion(e, value);
    if (c.standard) {
      c.kind = Conversion::Standard;
      return c;
    }
    if (is_nested_conversion || (!value->isRecord() && !n.type->isRecord()))
      return c;
    return userConversion(e, value, false);
  }

  const QualType target = to.element();
  const bool is_lvalue_reference = to->isLValueReference();
  QualType from = n.type;
  if (from->kind == TypeKind::Overload) {
    if (Function *f = target->isFunction() ? functionOfType(e, target) : nullptr) {
      c.kind = Conversion::Standard;
      c.standard = {.rank = StandardConversion::Exact, .is_reference = true, .from = f->type, .to = target};
      c.standard.is_rvalue_reference = !is_lvalue_reference, c.standard.binds_function = true;
      return c;
    }
    if (target->isFunction() || (is_lvalue_reference && !target.isConst()))
      return c;
  }
  const bool is_lvalue = n.isLValue() && !n.isXValue();
  const bool is_related = from->kind != TypeKind::Overload && isReferenceRelated(target, from);
  const bool is_compatible = is_related && isReferenceCompatible(target, from);
  auto bind = [&] {
    c.kind = Conversion::Standard;
    const bool is_same = isSimilar(target, from) || target->isFunction();
    c.standard = {.rank = is_same ? StandardConversion::Exact : StandardConversion::Conversion,
                  .is_derived_to_base = !is_same,
                  .is_reference = true,
                  .is_rvalue_reference = !is_lvalue_reference,
                  .binds_rvalue = !is_lvalue,
                  .binds_function = target->isFunction(),
                  .from = from,
                  .to = target};
    return c;
  };
  const bool is_bit_field = isBitField(e);
  if (is_lvalue_reference && is_lvalue && is_compatible && (!is_bit_field || topQuals(target) == QualType::Const))
    return bind();
  if (!is_related && from->isRecord() && !is_nested_conversion) {
    c = userConversion(e, to, false);
    if (!c && is_lvalue_reference && topQuals(target) == QualType::Const) {
      c = userConversion(e, types.referenceTo(target, true), false);
      c.standard.is_rvalue_reference = false, c.standard.binds_rvalue = true;
    }
    if (c)
      return c;
  }
  if (is_lvalue_reference && topQuals(target) != QualType::Const)
    return c;
  if (is_compatible && (!is_lvalue || target->isFunction()))
    return bind();
  // A temporary. One that is related would lose a qualifier, or hide that an lvalue is not moved.
  if (is_related && (!is_lvalue_reference || !is_compatible) && !(is_bit_field && is_lvalue_reference))
    return c;
  c = conversionTo(e, types.unqualified(target));
  // Nor does an rvalue reference bind a copy of what a function gives as an lvalue.
  if (c.kind == Conversion::User && !is_lvalue_reference && c.function &&
      c.function->function_kind == FunctionKind::Conversion) {
    const QualType result = c.function->type.element();
    if (result->isLValueReference() && isReferenceRelated(target, result.element()))
      return {};
  }
  if (c)
    c.standard.is_reference = true, c.standard.is_rvalue_reference = !is_lvalue_reference,
    c.standard.binds_rvalue = true, c.standard.to = target;
  return c;
}

//===----------------------------------------------------------------------===//
// Comparisons
//===----------------------------------------------------------------------===//

// Returns 1 if `a` is better, -1 if `b` is, otherwise 0.
int Parser::compareStandard(const StandardConversion &a, const StandardConversion &b) {
  if (a.rank != b.rank)
    return a.rank < b.rank ? 1 : -1;
  if (a.is_to_bool != b.is_to_bool)
    return b.is_to_bool ? 1 : -1;
  if (a.is_deprecated != b.is_deprecated)
    return b.is_deprecated ? 1 : -1;
  if (a.is_to_underlying != b.is_to_underlying && a.rank == StandardConversion::Promotion)
    return a.is_to_underlying ? 1 : -1;
  if (a.is_reference && b.is_reference && !a.is_plain_object && !b.is_plain_object) {
    if (a.binds_function && b.binds_function && a.is_rvalue_reference != b.is_rvalue_reference)
      return a.is_rvalue_reference ? -1 : 1;
    if (a.binds_rvalue && b.binds_rvalue && a.is_rvalue_reference != b.is_rvalue_reference)
      return a.is_rvalue_reference ? 1 : -1;
  }
  if (!a.to || !b.to || !a.from || !b.from)
    return 0;
  if (a.rank == StandardConversion::Conversion && (a.is_derived_to_base || a.is_to_void) &&
      (b.is_derived_to_base || b.is_to_void)) {
    if (a.is_to_void != b.is_to_void)
      return b.is_to_void ? 1 : -1;
    auto record = [](QualType t) { return t->isMemberPointer() ? t->params[0] : t->isPointer() ? t.element() : t; };
    const QualType ta = record(a.to), tb = record(b.to), fa = record(a.from), fb = record(b.from);
    const bool is_member = a.to->isMemberPointer() && b.to->isMemberPointer();
    if (ta->canonical != tb->canonical && fa->canonical == fb->canonical && ta->isRecord() && tb->isRecord()) {
      if (isBaseOf(tb, ta))
        return is_member ? -1 : 1;
      if (isBaseOf(ta, tb))
        return is_member ? 1 : -1;
    }
    if (ta->canonical == tb->canonical && fa->canonical != fb->canonical && fa->isRecord() && fb->isRecord()) {
      if (isBaseOf(fa, fb))
        return is_member ? -1 : 1;
      if (isBaseOf(fb, fa))
        return is_member ? 1 : -1;
    }
  }
  // They differ only in qualifiers: fewer are better.
  if (a.is_reference && b.is_reference) {
    if (isSameUnqualified(a.to, b.to) || isSimilar(a.to, b.to)) {
      const unsigned qa = topQuals(a.to), qb = topQuals(b.to);
      if (qa != qb)
        return !(qa & ~qb) ? 1 : !(qb & ~qa) ? -1 : 0;
      if (!isSame(types.unqualified(a.to), types.unqualified(b.to))) {
        const bool ab = addsQualifiers(a.to, b.to), ba = addsQualifiers(b.to, a.to);
        return ab == ba ? 0 : ab ? 1 : -1;
      }
    }
    return 0;
  }
  auto is_null = [](QualType t) { return t->kind == TypeKind::NullPtr || t->isInteger(); };
  if (((a.to->isPointer() && b.to->isPointer()) || (a.to->isMemberPointer() && b.to->isMemberPointer())) &&
      !is_null(a.from) && !is_null(b.from) && !isSameUnqualified(a.to, b.to) && isSimilar(a.to, b.to)) {
    const bool ab = addsQualifiers(a.to.element(), b.to.element()), ba = addsQualifiers(b.to.element(), a.to.element());
    return ab == ba ? 0 : ab ? 1 : -1;
  }
  // Only one may need more qualifiers behind the pointer: a reference to an array does not, or one of the results of
  // two conversion functions.
  auto is_qualified = [&](const StandardConversion &c) {
    const QualType to = c.to->isReference() ? c.to.element() : c.to;
    const QualType from = c.from->isArray() ? types.pointerTo(c.from.element()) : c.from;
    return to->isPointer() && from->isPointer() && !isSameUnqualified(from, to);
  };
  if (a.rank == StandardConversion::Exact && is_qualified(a) != is_qualified(b))
    return is_qualified(b) ? 1 : -1;
  if (types.has_noexcept_types && a.rank == StandardConversion::Exact && a.to->isPointer() && b.to->isPointer() &&
      a.to.element()->isFunction() && b.to.element()->isFunction() &&
      a.to.element().isNoexcept() != b.to.element().isNoexcept())
    return a.to.element().isNoexcept() ? 1 : -1;
  return 0;
}

int Parser::compareConversions(const Conversion &a, const Conversion &b) {
  if (a.is_initializer_list != b.is_initializer_list && a.kind != Conversion::Ellipsis &&
      b.kind != Conversion::Ellipsis)
    return a.is_initializer_list ? 1 : -1;
  if (a.array && b.array && isSame(a.array.element(), b.array.element())) {
    if (a.num_elements != b.num_elements)
      return a.num_elements < b.num_elements ? 1 : -1;
    if (a.array->is_unbounded != b.array->is_unbounded)
      return b.array->is_unbounded ? 1 : -1;
  }
  if (a.kind != b.kind)
    return a.kind < b.kind ? 1 : -1;
  if (a.kind == Conversion::Standard)
    return compareStandard(a.standard, b.standard);
  if (a.kind == Conversion::User && a.function == b.function && !a.is_ambiguous && !b.is_ambiguous)
    return compareStandard(a.standard, b.standard);
  return 0;
}

// Returns 1 if `a` is better, -1 if `b` is, otherwise 0.
int Parser::compareCandidates(const Candidate &a, const Candidate &b) {
  auto is_static = [](const Function &f) { return f.is_static_member && !f.hasExplicitObject(); };
  bool is_better = false, is_worse = false;
  const size_t count = std::min(a.conversions.size(), b.conversions.size());
  for (size_t i = 0; i != count; ++i) {
    // The object of a static function does not count.
    if (i == 0 && a.function && b.function && a.function->parent && b.function->parent &&
        (is_static(*a.function) || is_static(*b.function)) &&
        (a.conversions[0].standard.is_plain_object || b.conversions[0].standard.is_plain_object))
      continue;
    const int c = compareConversions(a.conversions[i], b.conversions[i]);
    is_better |= c > 0, is_worse |= c < 0;
  }
  if (is_better || is_worse)
    return is_better == is_worse ? 0 : is_better ? 1 : -1;
  if (a.result && b.result)
    if (int c = compareStandard(a.result, b.result))
      return c;
  // A builtin operator is worse than a function, but better than one of a template.
  auto beats_builtin = [](const Candidate &c) {
    return c.function && !(c.function->instance && c.function->instance->from);
  };
  if (!a.function || !b.function)
    return !a.function && !b.function ? 0 : (a.function ? beats_builtin(a) : !beats_builtin(b)) ? 1 : -1;
  if (a.is_direct != b.is_direct)
    return a.is_direct ? 1 : -1;
  auto template_of = [](const Candidate &c) {
    return c.guide ? c.guide : c.function->instance ? c.function->instance->from : nullptr;
  };
  const Template *const x = template_of(a), *const y = template_of(b);
  if (!x != !y)
    return y ? 1 : -1;
  if (x && x != y) {
    const bool is_reversed = a.is_reversed != b.is_reversed;
    const Function &f = *x->function;
    const bool has_object = count && f.parent && f.function_kind != FunctionKind::Constructor &&
                            (!is_static(f) || a.conversions[0].standard.is_plain_object);
    const size_t num_args = count - has_object;
    const bool xy = isMoreSpecialized(*x, *y, is_reversed, num_args),
               yx = isMoreSpecialized(*y, *x, is_reversed, num_args);
    if (xy != yx)
      return xy ? 1 : -1;
  }
  // Constraints only tell apart what has the same parameters.
  const std::span<const QualType> p = (x ? x->function : a.function)->type->params,
                                  q = (y ? y->function : b.function)->type->params;
  if (a.is_reversed != b.is_reversed || std::ranges::equal(p, q, [&](QualType s, QualType u) { return isSame(s, u); }))
    if (const int c = compareConstraints(*a.function, *b.function))
      return c;
  if (a.is_rewritten != b.is_rewritten)
    return b.is_rewritten ? 1 : -1;
  if (a.is_reversed != b.is_reversed)
    return b.is_reversed ? 1 : -1;
  // An inherited constructor is worse than one of the class.
  if (!a.function->inherited != !b.function->inherited)
    return a.function->inherited ? -1 : 1;
  if (a.function->function_kind == FunctionKind::Constructor && b.function->parent &&
      a.function->parent != b.function->parent) {
    if (isDerivedFrom(*a.function->parent, *b.function->parent))
      return 1;
    if (isDerivedFrom(*b.function->parent, *a.function->parent))
      return -1;
  }
  return int(a.function->attrs.rare->enable_if_token != 0) - int(b.function->attrs.rare->enable_if_token != 0);
}

const Candidate *Parser::bestCandidate(const std::vector<Candidate> &candidates, bool &is_ambiguous) {
  const Candidate *best = nullptr;
  for (const Candidate &c : candidates)
    if (!best || compareCandidates(c, *best) > 0)
      best = &c;
  is_ambiguous = false;
  for (const Candidate &c : candidates)
    if (&c != best && (!c.function || c.function != best->function) && compareCandidates(*best, c) <= 0) {
      is_ambiguous = true;
      return nullptr;
    }
  return best;
}

//===----------------------------------------------------------------------===//
// Candidates
//===----------------------------------------------------------------------===//

// Whether a member hides one of a base that a using-declaration names: both functions, or both templates.
bool Parser::hidesInherited(const Decl &own, const Decl &other) {
  if (own.kind == DeclKind::Function)
    return isSameSignature(static_cast<const Function &>(own), static_cast<const Function &>(other));
  const auto &a = static_cast<const Template &>(own), &b = static_cast<const Template &>(other);
  if (a.template_kind != Template::Function || b.template_kind != Template::Function || !a.function || !b.function ||
      !isSameFunction(*a.function, b.function->type, b.function->requires_token))
    return false;
  if (a.has_constraint != b.has_constraint)
    return false;
  // Other parameters make no difference without constraints.
  if (!a.has_constraint && !b.has_constraint && !a.requires_token && !b.requires_token)
    return true;
  return isSameParams(a.params, b.params) && isSameConstraint(a.requires_token, b.requires_token, a.params, b.params);
}

void Parser::collectOverloads(Decl *first, std::vector<Decl *> &out, uint32_t end) {
  const uint32_t here = position();
  auto add = [&](Decl *d) {
    const auto *f = d->kind == DeclKind::Function ? static_cast<const Function *>(d) : nullptr;
    // Namespaces do not tell functions of C apart.
    if (std::none_of(out.begin(), out.end(), [&](const Decl *o) {
          return o == d || (f && f->is_extern_c && o->kind == DeclKind::Function &&
                            static_cast<const Function *>(o)->is_extern_c && isSame(o->type, d->type));
        }))
      out.push_back(d);
  };
  // Its name is found by its type. Those to other types come next.
  if (first && first->kind == DeclKind::Function &&
      static_cast<const Function *>(first)->function_kind == FunctionKind::Conversion)
    return add(first);
  for (Decl *d = first; d; d = d->next) {
    if (d->order > end && d->scope && d->scope->kind == DeclScope::Namespace)
      continue;
    if (d->kind == DeclKind::Using) {
      Decl *target = static_cast<UsingDecl *>(d)->target;
      if (!target)
        continue;
      if (target->kind == DeclKind::Function || target->kind == DeclKind::Template || target->kind == DeclKind::Using) {
        std::vector<Decl *> inner;
        // Of a namespace it names only what is declared before it.
        if (static_cast<UsingDecl *>(d)->is_single)
          inner.push_back(target);
        else
          collectOverloads(target, inner, d->order ? std::min(end, d->order) : end);
        for (Decl *o : inner) {
          // One of the class hides one with the same parameters that a using-declaration names.
          bool is_hidden_by_other = false;
          if (d->scope && d->scope->kind == DeclScope::Class)
            for (Decl *own = first; own && !is_hidden_by_other; own = own->next)
              is_hidden_by_other = own->kind == o->kind && hidesInherited(*own, *o);
          if (!is_hidden_by_other)
            add(o);
        }
      }
      continue;
    }
    if (d->kind != DeclKind::Function &&
        (d->kind != DeclKind::Template || static_cast<Template *>(d)->template_kind != Template::Function))
      continue;
    // Which operator new an expression in a template uses, its instantiation shows.
    const Tok op = d->kind == DeclKind::Function ? static_cast<Function *>(d)->op : Tok::Eof;
    const bool is_allocation = op == Tok::New || op == Tok::Delete;
    if (d->is_hidden || (d->scope && d->scope->kind == DeclScope::Namespace && d->order >= here && !is_allocation))
      continue;
    add(d);
  }
}

// Whether the arguments fit; `object` is None for functions that are no members.
bool Parser::makeCandidate(Function &f, NodeId object, std::span<const NodeId> args, Candidate &c) {
  const size_t num_params = f.type->params.size();
  std::vector<NodeId> all;
  if (object != NodeId::None && f.hasExplicitObject()) {
    all.push_back(std::exchange(object, NodeId::None));
    all.insert(all.end(), args.begin(), args.end());
    args = all;
  }
  // The constraints of a function that cannot take the arguments may not even make sense.
  if (args.size() < f.num_required || (args.size() > num_params && !f.type->is_variadic) || !satisfiesConstraints(f))
    return false;
  if (f.inherited && args.size() == 1 && num_params && f.type->params[0]->isReference()) {
    // An inherited constructor does not copy objects of the derived class.
    const QualType p = f.type->params[0].element();
    if (p->isRecord() && isReferenceRelated(f.inherited->parent->type, p) && isReferenceRelated(p, f.parent->type))
      return false;
  }
  c.function = &f;
  if (f.parent && f.function_kind != FunctionKind::Constructor) {
    if (object == NodeId::None) {
      if (!f.is_static_member) {
        // Without an object only its name can be used, which is an error if it is chosen.
        c.conversions.push_back(
            {.kind = Conversion::Standard, .standard = {.rank = StandardConversion::Exact, .is_plain_object = true}});
      }
    } else {
      Conversion o = objectConversion(object, f);
      if (!o)
        return false;
      c.conversions.push_back(o);
    }
  }
  for (size_t i = 0; i != args.size(); ++i) {
    Conversion a;
    if (i < num_params)
      a = conversionTo(args[i], f.type.raw()->params[i]);
    else if (!typeOf(args[i])->isVoid())
      a.kind = Conversion::Ellipsis;
    if (!a || failed())
      return false;
    c.conversions.push_back(a);
  }
  return true;
}

// Whether the condition of the attribute enable_if is known to be true for the arguments.
bool Parser::isEnabled(Function &f, std::span<const NodeId> args) {
  const Token *const t = &tokens[f.attrs.rare->enable_if_token];
  if (!f.attrs.rare->enable_if_token || (t->is(Tok::True) && t[1].is(Tok::Comma)))
    return true;
  Function *&condition = enable_conditions[&f];
  if (!condition) {
    condition = cloneFunction(f, f.loc);
    condition->name = specialName("{enable_if}");
    condition->type = types.function(types.get(TypeKind::Bool), f.type.raw()->params, true, f.type->is_variadic);
    condition->attrs = {};
    condition->packs = f.packs;
    condition->function_kind = FunctionKind::Plain, condition->special = SpecialMember::None;
    condition->is_static_member = condition->is_constexpr = condition->is_condition = true;
    condition->is_defaulted = condition->is_deleted = condition->is_virtual = false;
    condition->instance = nullptr, condition->requires_token = condition->noexcept_token = 0;
    condition->access = Access::Public;
    condition->body_scope = f.body_scope ? f.body_scope : f.scope;
    condition->body_token = f.attrs.rare->enable_if_token;
  }
  Trial trial(*this);
  const UnevaluatedGuard guard(*this);
  ConstantValue value;
  const NodeId call = buildCall(*condition, NodeId::None, args, f.loc);
  const bool is_true = !failed() && evaluate(*body, call, value) && value.bits;
  return trial.succeed() && is_true;
}

void Parser::addCandidates(std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                           std::span<const TemplateArg> explicit_args, bool with_explicit,
                           std::vector<Candidate> &candidates) {
  std::vector<const Decl *> seen;
  for (Decl *d : found) {
    d = targetOf(d);
    if (std::find(seen.begin(), seen.end(), d) != seen.end())
      continue;
    seen.push_back(d);
    Function *f;
    if (d->kind == DeclKind::Template) {
      Template &tmpl = static_cast<Template &>(*d);
      if (tmpl.function->is_explicit && !with_explicit && !tmpl.function->requires_token)
        continue;
      f = deduceCall(tmpl, explicit_args, object, args);
    } else {
      f = explicit_args.data() ? nullptr : static_cast<Function *>(d);
    }
    if (failed())
      return;
    if (!f || (f->is_explicit && !with_explicit) || (object == NodeId::None && f->hasExplicitObject()))
      continue;
    Candidate c;
    if (makeCandidate(*f, object, args, c) && isEnabled(*f, args))
      candidates.push_back(std::move(c));
    if (failed())
      return;
  }
  if (object == NodeId::None || candidates.size() < 2)
    return;
  // What a using-declaration names counts as a member of the class that has it.
  const Record *derived = nullptr;
  for (const Candidate &c : candidates)
    if (const Record *r = c.function ? c.function->parent : nullptr; r && (!derived || isDerivedFrom(*r, *derived)))
      derived = r;
  for (Candidate &c : candidates)
    if (c.function && c.function->parent && c.function->parent != derived &&
        c.conversions[0].standard.is_derived_to_base && isDerivedFrom(*derived, *c.function->parent)) {
      StandardConversion &s = c.conversions[0].standard;
      s.is_derived_to_base = typeOf(object)->record != derived;
      s.rank = s.is_derived_to_base ? StandardConversion::Conversion : StandardConversion::Exact;
      s.to = derived->type.with(c.function->type->method_quals);
    }
}

std::string Parser::describeArguments(std::span<const NodeId> args) {
  std::string s;
  for (NodeId a : args)
    s += (s.empty() ? "" : ", ") + print(typeOf(a));
  return "(" + s + ")";
}

Function *Parser::resolve(std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                          std::span<const TemplateArg> explicit_args, bool with_explicit, std::string_view name,
                          SourceLoc loc) {
  std::vector<Candidate> candidates;
  addCandidates(found, object, args, explicit_args, with_explicit, candidates);
  if (failed())
    return nullptr;
  if (candidates.empty()) {
    fail(loc,
         "no matching function for call to '" + std::string(name) + "' (arguments: " + describeArguments(args) + ")");
    return nullptr;
  }
  bool is_ambiguous;
  const Candidate *best = bestCandidate(candidates, is_ambiguous);
  if (!best) {
    fail(loc, "call to '" + std::string(name) + "' is ambiguous (arguments: " + describeArguments(args) + ")");
    return nullptr;
  }
  return best->function;
}

//===----------------------------------------------------------------------===//
// Operators
//===----------------------------------------------------------------------===//

// The types that a builtin operator can get from an operand.
void Parser::operandTypes(NodeId e, bool with_explicit_bool, std::vector<QualType> &out) {
  const QualType type = typeOf(e);
  auto add_type = [&](QualType t) {
    if (t->isReference())
      t = t.element();
    if (t->isArray())
      t = types.pointerTo(types.qualified(t.element(), t.quals()));
    if (t->isFunction())
      t = types.pointerTo(t);
    t = t.unqualified();
    if (std::none_of(out.begin(), out.end(), [&](QualType o) { return o->canonical == t->canonical; }))
      out.push_back(t);
  };
  if (type->kind == TypeKind::Overload)
    return;
  if (!type->isRecord())
    return add_type(type);
  if (!completeRecord(*type->record))
    return;
  std::vector<Decl *> functions;
  collectConversions(*type->record, functions);
  for (Decl *d : functions)
    if (d->kind == DeclKind::Function) {
      auto *f = static_cast<Function *>(d);
      if ((!f->is_explicit || (with_explicit_bool && f->type.element()->isBool())) && satisfiesConstraints(*f))
        deduceResult(*f), add_type(f->type.element());
    } else if (const QualType result = static_cast<Template *>(d)->function->type.element();
               !result->is_dependent && result->isArithmetic()) {
      if (Function *f = static_cast<Template *>(d)->function->is_explicit
                            ? nullptr
                            : deduceConversion(static_cast<Template &>(*d), result);
          f && !f->is_explicit && satisfiesConstraints(*f))
        add_type(result);
    }
}

// The builtin operators that the operands convert to.
void Parser::addBuiltinCandidates(Tok op, std::span<const NodeId> args, std::vector<Candidate> &candidates) {
  const bool is_logical = op == Tok::AmpAmp || op == Tok::PipePipe || op == Tok::Exclaim;
  auto add_candidate = [&](std::span<const QualType> params) {
    Candidate c;
    for (size_t i = 0; i != args.size(); ++i) {
      Conversion a;
      if (typeOf(args[i])->isRecord()) {
        a = userConversion(args[i], params[i], is_logical);
      } else {
        a.standard = standardConversion(args[i], params[i]);
        a.kind = a.standard ? Conversion::Standard : Conversion::None;
      }
      if (!a || a.is_ambiguous)
        return;
      c.conversions.push_back(a);
      c.builtin[i] = params[i];
    }
    for (const Candidate &o : candidates)
      if (!o.function && o.builtin[0]->canonical == c.builtin[0]->canonical &&
          (args.size() == 1 || o.builtin[1]->canonical == c.builtin[1]->canonical))
        return;
    candidates.push_back(std::move(c));
  };
  if (is_logical) {
    const QualType b[] = {types.get(TypeKind::Bool), types.get(TypeKind::Bool)};
    return add_candidate(std::span(b).first(args.size()));
  }
  std::vector<QualType> a, b;
  operandTypes(args[0], false, a);
  if (args.size() == 2)
    operandTypes(args[1], false, b);
  // What a template converts to may be the pointer that the other operand is.
  auto add_pointers = [](std::vector<QualType> &to, const std::vector<QualType> &from) {
    std::copy_if(from.begin(), from.end(), std::back_inserter(to),
                 [](QualType x) { return x->isPointerLike() || x->isMemberPointer(); });
  };
  if (a.empty())
    add_pointers(a, b);
  else if (b.empty())
    add_pointers(b, a);
  auto promoted = [&](QualType t) {
    if (t->isEnum() && t->enumeration->is_scoped)
      return t;
    return t->isInteger() ? promotedType(opaque(t, 0)) : t;
  };
  const bool is_assignment = isAssignment(op);
  // What changes is an lvalue; "=" does not convert to one.
  auto changed = [&](QualType x) {
    return typeOf(args[0])->isRecord() ? types.referenceTo(x, /*is_rvalue=*/false) : x;
  };
  if (op == Tok::Equal && typeOf(args[0])->isRecord())
    return;
  // With several conversions to numbers there are always types that they are equally good for.
  auto add_ambiguous = [&] {
    for (size_t i = 0; i != args.size(); ++i) {
      if (!typeOf(args[i])->isRecord() ||
          std::ranges::count_if(i ? b : a, [](QualType t) { return t->isArithmetic(); }) < 2)
        continue;
      const auto same = std::ranges::find_if(candidates, [&](const Candidate &c) {
        return !c.function && c.builtin[i]->isArithmetic() && !c.conversions[i].is_ambiguous;
      });
      if (same == candidates.end())
        continue;
      Candidate c = *same;
      c.conversions[i].is_ambiguous = true, c.conversions[i].function = nullptr;
      candidates.push_back(std::move(c));
    }
  };
  if (args.size() == 1) {
    for (QualType x : a)
      if (!x->isRecord() && !(x->isEnum() && x->enumeration->is_scoped)) {
        const QualType p[] = {op == Tok::PlusPlus || op == Tok::MinusMinus ? changed(x) : promoted(x)};
        add_candidate(p);
      }
    return add_ambiguous();
  }
  const bool is_equality = op == Tok::EqualEqual || op == Tok::ExclaimEqual;
  const bool is_comparison = is_equality || op == Tok::Less || op == Tok::Greater || op == Tok::LessEqual ||
                             op == Tok::GreaterEqual || op == Tok::Spaceship;
  for (QualType x : a)
    for (QualType y : b) {
      if (x->isRecord() || y->isRecord())
        continue;
      auto is_unordered = [](QualType t) {
        return t->isMemberPointer() || (t->isPointer() && t.element()->isFunction());
      };
      if (op == Tok::Spaceship && (is_unordered(x) || is_unordered(y)))
        continue;
      if (x->isArithmetic() && y->isArithmetic()) {
        const bool has_scoped =
            (x->isEnum() && x->enumeration->is_scoped) || (y->isEnum() && y->enumeration->is_scoped);
        if (has_scoped && (!is_comparison || x->canonical != y->canonical))
          continue;
        const QualType p[] = {is_assignment ? changed(x) : promoted(x), promoted(y)}, same[] = {x, y};
        if (is_comparison && x->isEnum() && x->canonical == y->canonical)
          add_candidate(same);
        add_candidate(p);
      } else if (x->isPointerLike() || y->isPointerLike() || x->isMemberPointer() || y->isMemberPointer()) {
        const bool px = x->isPointerLike() || x->isMemberPointer(), py = y->isPointerLike() || y->isMemberPointer();
        if (px && py) {
          // One converts to the other.
          const QualType first[] = {x, x}, second[] = {y, y}, own[] = {x, y};
          if (op == Tok::Minus) {
            add_candidate(own);
          } else if (op == Tok::ArrowStar) {
            if (x->isPointer() && y->isMemberPointer() &&
                (isSameUnqualified(y->params[0], x.element()) || isBaseOf(y->params[0], x.element())))
              add_candidate(own);
          } else if (is_comparison) {
            const size_t before = candidates.size();
            add_candidate(first);
            if (candidates.size() == before)
              add_candidate(second);
            if (candidates.size() == before && x->isPointer() && y->isPointer())
              add_candidate(own);
          }
        } else if (op == Tok::Plus || op == Tok::Minus || op == Tok::LBracket || op == Tok::PlusEqual ||
                   op == Tok::MinusEqual ||
                   (is_comparison && (px ? isNullConstant(args[1]) : isNullConstant(args[0])))) {
          const QualType index = types.get(TypeKind::Long);
          const QualType p[] = {px              ? (is_assignment ? changed(x) : x)
                                : is_comparison ? y
                                                : index,
                                py              ? y
                                : is_comparison ? x
                                                : index};
          add_candidate(p);
        }
      } else if (op != Tok::LBracket && (x->isVector() || y->isVector())) {
        const QualType p[] = {x, y};
        add_candidate(p);
      }
    }
  add_ambiguous();
}

// The operands of the call that an assignment is.
void Parser::evaluateFromRight(NodeId e) {
  if (!failed() && node(e).is(NodeKind::Deref))
    e = node(e).a;
  if (!failed() && node(e).is(NodeKind::Call))
    node(e).extra = 1;
}

bool Parser::isAssignment(Tok op) {
  switch (op) {
  case Tok::Equal:
  case Tok::PlusEqual:
  case Tok::MinusEqual:
  case Tok::StarEqual:
  case Tok::SlashEqual:
  case Tok::PercentEqual:
  case Tok::AmpEqual:
  case Tok::PipeEqual:
  case Tok::CaretEqual:
  case Tok::LessLessEqual:
  case Tok::GreaterGreaterEqual:
    return true;
  default:
    return false;
  }
}

void Parser::collectOperators(Tok op, NodeId object, std::span<const NodeId> args, bool is_member_only,
                              std::vector<Decl *> &members, std::vector<Decl *> &others) {
  std::string text = op == Tok::LParen     ? "operator()"
                     : op == Tok::LBracket ? "operator[]"
                                           : std::string("operator") + spelling(op);
  const Identifier *name = specialName(text);
  if (typeOf(object)->isRecord() && completeRecord(*typeOf(object)->record))
    collectOverloads(lookupMember(*typeOf(object)->record, name), members);
  if (is_member_only || failed())
    return;
  // Members of the class around the expression are not found.
  auto *local = static_cast<Decl *>(name->decl);
  std::vector<Decl *> found;
  if (local) {
    found.push_back(local);
  } else {
    DeclScope *const inner = names;
    for (DeclScope *s = names; s; s = s->parent)
      if (s->kind == DeclScope::Namespace) {
        names = s;
        if (Decl *d = lookupUnqualified(name))
          found.push_back(d);
        break;
      }
    names = inner;
  }
  for (Decl *d : found)
    collectOverloads(d, others);
  std::vector<Decl *> by_args;
  lookupByArguments(name, args, by_args);
  for (Decl *d : by_args)
    if (std::find(others.begin(), others.end(), targetOf(d)) == others.end())
      others.push_back(targetOf(d));
}

// Returns None if the operator is a builtin one, after converting the operands to its types.
NodeId Parser::overloadedOperator(Tok op, std::span<NodeId> args, SourceLoc loc, bool is_postfix) {
  auto is_overloadable = [&](NodeId e) { return typeOf(e)->isRecord() || typeOf(e)->isEnum(); };
  if (!is_overloadable(args[0]) && (args.size() == 1 || !is_overloadable(args[1])))
    return NodeId::None;
  for (NodeId &a : args)
    if (typeOf(a)->isRecord() && !completeRecord(*typeOf(a)->record) && (op == Tok::Amp || op == Tok::Comma))
      return NodeId::None;
  const bool is_member_only = op == Tok::Equal || op == Tok::LBracket || op == Tok::LParen || op == Tok::Arrow;
  std::vector<Decl *> members, others;
  collectOperators(op, args[0], args, is_member_only, members, others);
  std::vector<NodeId> operands(args.begin(), args.end());
  if (is_postfix)
    operands.push_back(constant(0, types.intType(), loc));
  std::vector<Candidate> candidates;
  const std::span<const NodeId> all(operands);
  addCandidates(members, operands[0], all.subspan(1), {}, false, candidates);
  auto add_others = [&](std::span<Decl *const> list, std::span<const NodeId> values) {
    const size_t first = candidates.size();
    addCandidates(list, NodeId::None, values, {}, false, candidates);
    // [over.match.oper]/3: without operands of classes it needs a parameter of the enumeration.
    if (std::ranges::any_of(values, [&](NodeId e) { return typeOf(e)->isRecord(); }))
      return;
    auto has_enum = [&](const Candidate &c) {
      const std::span<const QualType> params = c.function->type->params;
      for (size_t i = 0; i != std::min(params.size(), values.size()); ++i)
        if (typeOf(values[i])->isEnum() &&
            isSameUnqualified(params[i]->isReference() ? params[i].element() : params[i], typeOf(values[i])))
          return true;
      return false;
    };
    candidates.erase(std::remove_if(candidates.begin() + first, candidates.end(), std::not_fn(has_enum)),
                     candidates.end());
  };
  add_others(others, all);
  const bool is_cxx20 = options.lang.standard >= LangOptions::CXX20;
  const bool is_relational = op == Tok::Less || op == Tok::Greater || op == Tok::LessEqual || op == Tok::GreaterEqual;
  Tok base = op;
  if (is_cxx20 && args.size() == 2 && !failed()) {
    base = op == Tok::ExclaimEqual ? Tok::EqualEqual : is_relational ? Tok::Spaceship : op;
    if (base == Tok::EqualEqual || base == Tok::Spaceship) {
      const NodeId reversed[] = {args[1], args[0]};
      std::vector<Decl *> m = members, o = others, rm, ro;
      size_t first = candidates.size();
      if (base != op) {
        m.clear(), o.clear();
        collectOperators(base, args[0], args, false, m, o);
        if (base == Tok::EqualEqual)
          std::erase_if(
              m, [&](Decl *d) { return d->kind == DeclKind::Function && static_cast<Function *>(d)->is_deleted; });
        addCandidates(m, args[0], all.subspan(1), {}, false, candidates);
        add_others(o, all);
      }
      for (size_t i = first; i != candidates.size(); ++i)
        candidates[i].is_rewritten = true;
      first = candidates.size();
      collectOperators(base, args[1], reversed, false, rm, ro);
      // With a matching != the == is not turned around.
      if (base == Tok::EqualEqual)
        std::erase_if(rm, [&](Decl *d) { return hasMatchingNotEqual(d); });
      if (base == Tok::EqualEqual)
        std::erase_if(ro, [&](Decl *d) { return hasMatchingNotEqual(d); });
      addCandidates(rm, args[1], std::span(reversed).subspan(1), {}, false, candidates);
      add_others(ro, reversed);
      for (size_t i = first; i != candidates.size(); ++i) {
        candidates[i].is_rewritten = candidates[i].is_reversed = true;
        std::swap(candidates[i].conversions[0], candidates[i].conversions[1]);
      }
    }
  }
  if (failed())
    return errorNode(loc);
  const bool has_builtin = op != Tok::LParen && op != Tok::Arrow && op != Tok::Comma && op != Tok::Amp &&
                           !(op == Tok::Equal && typeOf(args[0])->isRecord());
  if (has_builtin || (op == Tok::Amp && args.size() == 2))
    addBuiltinCandidates(op, args, candidates);
  if (failed())
    return errorNode(loc);
  if (candidates.empty()) {
    if (op == Tok::Comma || (op == Tok::Amp && args.size() == 1))
      return NodeId::None;
    if (!typeOf(args[0])->isRecord() && (args.size() == 1 || !typeOf(args[1])->isRecord()))
      return NodeId::None;
    if (op == Tok::ArrowStar)
      return NodeId::None;
    auto type_of = [&](size_t i) { return "'" + print(typeOf(args[i])) + "'"; };
    fail(loc, op == Tok::LBracket ? "type " + type_of(0) + " does not provide a subscript operator"
              : op == Tok::PlusPlus || op == Tok::MinusMinus
                  ? std::string("cannot ") + (op == Tok::PlusPlus ? "increment" : "decrement") + " value of type " +
                        type_of(0)
              : args.size() == 1 ? "invalid argument type " + type_of(0) + " to unary expression"
                                 : "invalid operands to binary expression (" + type_of(0) + " and " + type_of(1) + ")");
    return errorNode(loc);
  }
  bool is_ambiguous;
  const Candidate *best = bestCandidate(candidates, is_ambiguous);
  if (!best) {
    fail(loc, std::string("use of overloaded operator '") + spelling(op) + "' is ambiguous with operands " +
                  describeArguments(args));
    return errorNode(loc);
  }
  if (!best->function) {
    for (size_t i = 0; i != args.size(); ++i)
      if (typeOf(args[i])->isRecord())
        args[i] = convertByFunction(args[i], best->conversions[i], best->builtin[i], loc);
      else if (node(args[i]).is(NodeKind::OverloadSet))
        args[i] = applyStandard(args[i], best->builtin[i], loc);
    return NodeId::None;
  }
  Function &f = *best->function;
  if (best->is_reversed)
    std::swap(operands[0], operands[1]);
  NodeId result;
  if (f.parent && !f.hasExplicitObject())
    result = buildCall(f, operands[0], std::span(operands).subspan(1), loc);
  else
    result = buildCall(f, NodeId::None, operands, loc);
  if (args.size() == 2 && isAssignment(op))
    evaluateFromRight(result);
  if (!best->is_rewritten || base == op || failed())
    return best->is_reversed && op == Tok::Spaceship && !failed()
               ? binaryOperator(Tok::Spaceship, constant(0, types.intType(), loc), result, loc)
               : result;
  if (op == Tok::ExclaimEqual)
    return unaryCXX(Tok::Exclaim, result, loc);
  // x < y is (x <=> y) < 0 or 0 < (y <=> x).
  NodeId zero = constant(0, types.intType(), loc);
  return best->is_reversed ? binaryOperator(op, zero, result, loc) : binaryOperator(op, result, zero, loc);
}

bool Parser::hasMatchingNotEqual(Decl *equal) {
  const Decl *f = equal->kind == DeclKind::Template ? static_cast<Template *>(equal)->function : equal;
  if (!equal->scope)
    return false;
  for (Decl *d = find(*equal->scope, specialName("operator!=")); d; d = d->next) {
    Decl *target = targetOf(d);
    const Decl *g = target->kind == DeclKind::Template ? static_cast<Template *>(target)->function : target;
    if (target->kind == equal->kind && g->type->params.size() == f->type->params.size() &&
        std::equal(g->type->canonical->params.begin(), g->type->canonical->params.end(),
                   f->type->canonical->params.begin()))
      return true;
  }
  return false;
}
} // namespace lamvil::hir
