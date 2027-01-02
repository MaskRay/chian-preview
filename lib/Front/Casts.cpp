//===- Casts.cpp - Casts and objects made from types ----------------------===//
#include "Front/Unit.h"

namespace lamvil::front {
static NodeId asXValue(const Cx &cx, NodeId object) {
  if (object != Bad)
    cx.node(object).flags |= Node::XValue;
  return object;
}

static NodeId withRule(const Cx &cx, NodeId r, CastRule rule) {
  if (r != Bad && cx.node(r).is(NodeKind::Cast))
    cx.node(r).extra = rule;
  return r;
}

static NodeId failSmaller(Unit &u, const Cx &cx, QualType type, SourceLoc loc) {
  return cx.fail(loc, "cast from pointer to smaller type '" + u.print(type) + "' loses information");
}

NodeId Operators::staticCastBack(const Cx &cx, NodeId e, QualType type, SourceLoc loc) {
  const NodeId value = u.nodes.rvalue(cx, e);
  if (value == Bad)
    return Bad;
  const QualType from = cx.typeOf(value);
  if (type->isVector() && from->isReal())
    return u.nodes.splat(cx, value, type, loc);
  if (type->isPointer() && from->isPointer()) {
    const QualType a = from.element(), b = type.element();
    // The qualifiers of an array are those of its elements.
    auto quals = [](QualType t) { return t.quals() | elementOf(t).quals(); };
    if (quals(a) & ~quals(b) & ~unsigned(QualType::Restrict))
      return NodeId::None;
    if (a->isVoid() && !b->isFunction())
      return withRule(cx, u.nodes.cast(cx, value, type, false),
                      b->isVoid() || u.since(LangOptions::CXX26) ? AnyCast : CastFromVoid);
    if (a->isRecord() && b->isRecord() && u.overloading.isBaseOf(a, b))
      return checkBaseAccess(cx, *b->record, *a->record, loc) ? u.overloading.pointerToDerived(cx, value, type, loc)
                                                              : Bad;
    if (a->canonical == b->canonical || u.overloading.isSimilar(a, b))
      return u.nodes.cast(cx, value, type, false);
    return NodeId::None;
  }
  if (type->isMemberPointer() && from->isMemberPointer() && u.overloading.isBaseOf(type->params[0], from->params[0]))
    return adjustMemberPointer(cx, value, type, loc);
  if (type->isEnum() && (from->isInteger() || from->isFloat()))
    return u.nodes.cast(cx, value, type, false);
  if (from->isEnum() && (type->isInteger() || type->isFloat()))
    return u.nodes.cast(cx, value, type, false);
  return NodeId::None;
}

NodeId Operators::adjustMemberPointer(const Cx &cx, NodeId e, QualType type, SourceLoc loc) {
  if (e == Bad)
    return Bad;
  const QualType from = cx.typeOf(e);
  const bool is_derived = u.overloading.isBaseOf(from->params[0], type->params[0]);
  const Record &base = *(is_derived ? from : type)->params[0]->record,
               &derived = *(is_derived ? type : from)->params[0]->record;
  if (!checkBaseAccess(cx, derived, base, loc))
    return Bad;
  NodeId object = u.nodes.opaque(cx, u.types.pointerTo(derived.type), loc);
  object = u.overloading.toBase(cx, u.nodes.dereference(cx, object, loc), base, loc);
  if (object == Bad)
    return Bad;
  int64_t offset = 0;
  for (NodeId n = object; cx.node(n).is(NodeKind::ToBase); n = cx.node(n).a) {
    const BaseClass &b = cx.typeOf(cx.node(n).a)->record->bases[uint32_t(cx.node(n).b)];
    if (b.is_virtual)
      return cx.fail(loc, "conversion from pointer to member of class '" + u.print(from->params[0]) +
                              "' via virtual base is not allowed");
    offset += b.offset;
  }
  if (!is_derived)
    offset = -offset;
  type = type.unqualified();
  if (cx.node(e).is(NodeKind::MemberConstant)) {
    const Node n = cx.node(e);
    const NodeId r =
        u.nodes.add(cx, NodeKind::MemberConstant, type, loc, NodeId::None, NodeId(uint32_t(n.b) + uint32_t(offset)));
    cx.node(r).decl = n.decl;
    return r;
  }
  return u.nodes.add(cx, NodeKind::AdjustMemberPointer, type, loc, e,
                     u.nodes.constant(cx, offset, u.types.get(TypeKind::Long), loc));
}

NodeId Operators::staticCast(const Cx &cx, NodeId e, QualType type, SourceLoc loc, bool with_other) {
  auto invalid = [&] {
    if (cx.failed())
      return Bad;
    return with_other ? NodeId::None
                      : cx.fail(loc, "static_cast from '" + u.print(u.overloading.shownType(cx, e)) + "' to '" +
                                         u.print(type) + "' is not allowed");
  };
  if (e == Bad)
    return Bad;
  if (type->isVoid())
    return u.nodes.toVoid(cx, resolveName(cx, e));
  if (type->isReference()) {
    const QualType target = type.element();
    const QualType from = cx.typeOf(e);
    if (cx.node(e).isLValue() || cx.typeOf(e)->isFunction()) {
      if (type->kind == TypeKind::RValueReference && !target->isFunction() &&
          u.overloading.isReferenceCompatible(target, from)) {
        if (target->isRecord() && !checkBaseAccess(cx, *from->record, *target->record, loc))
          return Bad;
        // A bit-field and an element of a vector have no address.
        NodeId object =
            u.init.isBitField(cx, e)
                ? u.init.materialize(cx, u.init.convertCopy(cx, u.types.unqualified(target), e, "casting", loc), loc)
                : u.init.toXValue(cx, e, loc);
        if (target->isRecord() && from->record != target->record)
          object = u.overloading.toBase(cx, object, *target->record, loc);
        if (object == Bad)
          return Bad;
        if (!u.overloading.isSame(cx.typeOf(object), target))
          cx.node(object).type = target;
        return object;
      }
      if (from->isRecord() && target->isRecord() && u.overloading.isBaseOf(from, target) &&
          !(from.quals() & ~target.quals()) && (type->kind == TypeKind::RValueReference || !cx.node(e).isXValue())) {
        if (!u.decls.complete(as<Class>(*target->record)) && cx.failed())
          return Bad;
        if (!checkBaseAccess(cx, *target->record, *from->record, loc))
          return Bad;
        NodeId object = u.overloading.toDerived(cx, e, *target->record, loc);
        if (object == Bad)
          return Bad;
        cx.node(object).type = target;
        return type->isLValueReference() ? object : u.init.toXValue(cx, object, loc);
      }
    }
    // An object that is there gives no temporary with other qualifiers inside.
    const bool is_object = type->kind == TypeKind::RValueReference && cx.node(e).isLValue() && !target->isRecord() &&
                           !target->isFunction() && u.overloading.isReferenceRelated(target, from);
    // What a conversion gives comes before a temporary, and it can be explicit.
    auto converted = [&](QualType to) {
      return cx.typeOf(e)->isRecord() && !u.overloading.isReferenceRelated(target, from)
                 ? u.overloading.userConversion(cx, e, to, /*with_explicit=*/true)
                 : Conversion();
    };
    const bool takes_value = !type->isLValueReference() || (target.isConst() && !target.isVolatile());
    if (is_object ||
        (!converted(type) && !(takes_value && converted(u.types.referenceTo(target, /*is_rvalue=*/true))) &&
         !u.overloading.conversionTo(cx, e, type))) {
      if (cx.failed())
        return Bad;
      // Only a list makes a temporary with an explicit constructor.
      if (type->isLValueReference() || !target->isRecord() || !cx.node(e).is(NodeKind::BracedList))
        return invalid();
      return staticCast(cx, u.init.initializeDirect(cx, u.types.unqualified(target), {&e, 1}, loc), type, loc,
                        with_other);
    }
    const NodeId r = u.init.referTo(cx, u.init.bindReference(cx, type, e, loc, /*with_explicit=*/true), loc);
    return type->kind == TypeKind::RValueReference && !target->isFunction() ? asXValue(cx, r) : r;
  }
  if (type->isRecord() || cx.typeOf(e)->isRecord() || cx.node(e).is(NodeKind::BracedList)) {
    if (with_other && !type->isRecord() && !u.overloading.userConversion(cx, e, type, true))
      return invalid();
    return u.init.initializeDirect(cx, type.unqualified(), {&e, 1}, loc);
  }
  if (type->isArray() && u.since(LangOptions::CXX20))
    return u.init.initializeDirect(cx, type, {&e, 1}, loc);
  if (type->isArray() || type->isFunction())
    return invalid();
  // A direct initialization, unlike a copy.
  if (type->isBool() && cx.typeOf(e)->kind == TypeKind::NullPtr)
    return u.nodes.cast(cx, u.nodes.rvalue(cx, e), type);
  if (u.overloading.conversionTo(cx, e, type)) {
    const NodeId r = u.init.convertCopy(cx, type, e, "casting", loc);
    if (r != Bad && cx.node(r).is(NodeKind::Load))
      return u.nodes.add(cx, NodeKind::Cast, type.unqualified(), loc, r);
    return r;
  }
  if (cx.failed())
    return Bad;
  if (cx.node(e).is(NodeKind::OverloadSet)) {
    Function *f = type->isMemberPointer() ? u.overloading.functionOfType(cx, e, type, /*is_any_class=*/true) : nullptr;
    if (!f)
      return invalid();
    if (!u.overloading.checkAddress(cx, *f, e, type, loc))
      return Bad;
    e = addressOfFunction(cx, *f, e, loc);
    if (e == Bad)
      return Bad;
  }
  const NodeId r = staticCastBack(cx, e, type, loc);
  return r == NodeId::None ? invalid() : r;
}

NodeId Operators::constCast(const Cx &cx, NodeId e, QualType type, SourceLoc loc, bool is_c_style) {
  e = resolveName(cx, e);
  if (e == Bad)
    return Bad;
  // (const int &)x.bit_field is a static_cast, which makes a temporary.
  if (type->isReference() && cx.node(e).isLValue() && !(is_c_style && u.init.isBitField(cx, e)) &&
      u.overloading.isSimilar(type.element(), cx.typeOf(e), /*with_bounds=*/true) &&
      (type->kind == TypeKind::RValueReference || !cx.node(e).isXValue())) {
    const NodeId r = u.init.referTo(cx, u.nodes.cast(cx, u.init.addressOfObject(cx, e, loc), type), loc);
    return type->kind == TypeKind::RValueReference ? asXValue(cx, r) : r;
  }
  // [expr.const.cast]/4: of the values only objects of classes and arrays.
  if (type->kind == TypeKind::RValueReference &&
      u.overloading.isSimilar(type.element(), cx.typeOf(e), /*with_bounds=*/true) &&
      (is_c_style || cx.typeOf(e)->isRecord() || cx.typeOf(e)->isArray())) {
    const NodeId object = u.init.materialize(cx, e, loc);
    if (object != Bad)
      cx.node(object).type = type.element();
    return object;
  }
  if (!is_c_style && !type->isReference() &&
      !((type->isPointer() || type->isMemberPointer()) && !type.element()->isFunction()))
    return cx.fail(loc, type->isPointer()
                            ? "const_cast to '" + u.print(type) + "', which is a pointer to function"
                            : "const_cast to '" + u.print(type) +
                                  "', which is not a reference, pointer-to-object, or pointer-to-data-member");
  if (type->isReference() || type->isRecord())
    return NodeId::None;
  const NodeId value = u.nodes.rvalue(cx, e);
  if (value == Bad)
    return Bad;
  return u.overloading.isSimilar(type, cx.typeOf(value), /*with_bounds=*/true) ? u.nodes.cast(cx, value, type, false)
                                                                               : NodeId::None;
}

// Whether a pointer or reference to an object with qualifiers becomes one to an object without them, at any level.
static bool castsAwayQualifiers(QualType to, QualType from) {
  auto element = [](QualType t) {
    while (t->isArray())
      t = t.element();
    return t;
  };
  bool is_const = true;
  while ((to->isPointer() && from->isPointer()) || (to->isMemberPointer() && from->isMemberPointer())) {
    to = element(to.element()), from = element(from.element());
    if ((from.quals() & ~to.quals() & ~unsigned(QualType::Restrict)) ||
        (to.quals() != from.quals() && !is_const && !to->isFunction()))
      return true;
    is_const &= to.isConst();
  }
  return false;
}

NodeId Operators::reinterpretCast(const Cx &cx, NodeId e, QualType type, SourceLoc loc) {
  if (e == Bad)
    return Bad;
  if (cx.node(e).is(NodeKind::OverloadSet) && (type->isPointer() || type->isMemberPointer()))
    if (Function *f = u.overloading.functionOfType(cx, e, type, /*is_any_class=*/true))
      e = u.overloading.checkAddress(cx, *f, e, type, loc) ? addressOfFunction(cx, *f, e, loc) : Bad;
  e = resolveName(cx, e);
  if (e == Bad)
    return Bad;
  if (type->isReference()) {
    if (!cx.node(e).isLValue() && !cx.typeOf(e)->isFunction())
      return NodeId::None;
    const NodeId address = cx.typeOf(e)->isFunction() ? u.nodes.rvalue(cx, e) : u.init.addressOfObject(cx, e, loc);
    const NodeId r = u.init.referTo(cx, withRule(cx, u.nodes.cast(cx, address, type, false), ReinterpretCast), loc);
    return type->kind == TypeKind::RValueReference && !type.element()->isFunction() ? asXValue(cx, r) : r;
  }
  e = u.nodes.rvalue(cx, e);
  if (e == Bad)
    return Bad;
  const QualType from = cx.typeOf(e);
  const bool is_integer = type->isInteger() && !type->isEnum();
  if (is_integer && from->isPointerLike() && sizeOf(type) < 8)
    return failSmaller(u, cx, type, loc);
  if ((type->isPointer() && (from->isPointer() || from->isInteger())) ||
      (is_integer && from->isPointerLike() && sizeOf(type) >= 8) ||
      (from->canonical == type->canonical && (type->isInteger() || type->isMemberPointer())))
    return withRule(cx,
                    (type->isPointer() && from->isInteger()) || (is_integer && from->isPointerLike())
                        ? u.nodes.add(cx, NodeKind::Cast, type.unqualified(), loc, e)
                        : u.nodes.cast(cx, e, type, false),
                    ReinterpretCast);
  if (type->isMemberPointer() && from->isMemberPointer() &&
      type.element()->isFunction() == from.element()->isFunction())
    return withRule(cx, u.nodes.add(cx, NodeKind::Cast, type.unqualified(), loc, e), ReinterpretCast);
  if (type->isVector() || from->isVector())
    return sizeOf(type) == sizeOf(from) ? u.nodes.cast(cx, e, type, false) : NodeId::None;
  return NodeId::None;
}

NodeId Operators::qualifyValue(const Cx &cx, NodeId value, QualType type) {
  // An evaluated temporary is checked where it is materialized or destroyed.
  if (value != Bad && value != NodeId::None && cx.is_unevaluated && elementOf(type)->isRecord() &&
      !u.classes.useDestructor(cx, *elementOf(type)->record, cx.locOf(value)))
    return Bad;
  const uint32_t quals = elementOf(type).quals();
  if (quals && (type->isRecord() || type->isArray()) && value != Bad && value != NodeId::None &&
      !cx.node(value).isLValue())
    cx.node(value).type = u.types.qualified(cx.typeOf(value), quals);
  return value;
}

NodeId Operators::castCXX(const Cx &cx, NodeId e, QualType type, SourceLoc loc) {
  if (e == Bad)
    return Bad;
  if (type->isVoid())
    return u.nodes.toVoid(cx, resolveName(cx, e));
  // (int[])(42) and (int[2])x initialize an array, like static_cast.
  if (type->isArray() && u.since(LangOptions::CXX20))
    return u.init.initializeDirect(cx, type, {&e, 1}, loc);
  const Node n = cx.node(e);
  if (!n.is(NodeKind::OverloadSet) && !n.is(NodeKind::BracedList) && !type->isReference() && !type->isRecord() &&
      !n.type->isRecord()) {
    // Scalars: what C does, except for the classes that pointers refer to.
    const NodeId value = u.nodes.rvalue(cx, e);
    if (value == Bad)
      return Bad;
    const QualType from = cx.typeOf(value);
    const bool is_related =
        type->isPointer() && from->isPointer() && type.element()->isRecord() && from.element()->isRecord() &&
        (u.overloading.isBaseOf(type.element(), from.element()) ||
         (from.element()->record->is_complete && u.overloading.isBaseOf(from.element(), type.element())));
    if (is_related)
      return u.overloading.isBaseOf(type.element(), from.element())
                 ? u.overloading.pointerToBase(cx, value, type, loc)
                 : u.overloading.pointerToDerived(cx, value, type, loc);
    // Only integers take an address or the bits of a vector.
    const bool is_not_vector = from->isVector()
                                   ? !type->isVector() && !type->isInteger()
                                   : type->isVector() && !type->is_ext && (!from->isInteger() || from->isEnum());
    if (is_not_vector || (from->isPointerLike() && (type->isEnum() || type->isFloat() || type->isComplex())))
      return cx.fail(loc, "cannot cast from type '" + u.print(from) + "' to type '" + u.print(type) + "'");
    if (from->isPointerLike() && type->isInteger() && !type->isBool() && sizeOf(type) < 8)
      return failSmaller(u, cx, type, loc);
    if (!type->isMemberPointer() && !from->isMemberPointer() && type->kind != TypeKind::NullPtr) {
      // A folded (long)nullptr would be a constant expression.
      if (from->isPointerLike() && type->isInteger() && !type->isBool())
        return withRule(cx, u.nodes.add(cx, NodeKind::Cast, type.unqualified(), loc, value), ReinterpretCast);
      const NodeId r = u.nodes.explicitCast(cx, value, type, loc);
      if (!type->isPointer() || type.element()->isVoid())
        return r;
      if (from->isPointer() && from.element()->isVoid())
        return withRule(cx, r, u.since(LangOptions::CXX26) ? AnyCast : CastFromVoid);
      return from->isPointer() && u.overloading.isSimilar(type, from) ? r : withRule(cx, r, ReinterpretCast);
    }
    // A constant of another function can only be read once.
    e = value;
  }
  auto drop_quals = [&] {
    if (type->isReference() && cx.node(e).isLValue() && cx.typeOf(e).quals() & ~type.element().quals()) {
      const Node o = cx.node(e);
      const NodeId object = cx.body().nodes.push(o);
      cx.node(object).type = o.type.unqualified();
      e = object;
    }
  };
  if (!n.is(NodeKind::OverloadSet) && (type->isReference() || type->isPointer() || type->isMemberPointer())) {
    if (NodeId r = constCast(cx, e, type, loc); r != NodeId::None)
      return r;
    // The qualifiers only matter for the conversion functions that can be called.
    if (type->isReference() && !(n.type->isRecord() && !u.overloading.isReferenceRelated(type.element(), n.type) &&
                                 !u.overloading.isReferenceRelated(n.type, type.element())))
      drop_quals();
  }
  // Not for the arguments of a constructor.
  Cx inner = cx;
  inner.ignores_base_access = !type->isRecord();
  if (const NodeId r = staticCast(inner, e, type, loc, true); r != NodeId::None)
    return qualifyValue(cx, r, type);
  drop_quals();
  if (const NodeId r = reinterpretCast(cx, e, type, loc); r != NodeId::None)
    return r;
  return cx.fail(loc, "cannot cast from type '" + u.print(cx.typeOf(e)) + "' to type '" + u.print(type) + "'");
}

NodeId Operators::dynamicCast(const Cx &cx, NodeId e, QualType type, SourceLoc loc) {
  const bool is_reference = type->isReference();
  const QualType target = type->isReference() || type->isPointer() ? type.element() : QualType();
  e = resolveName(cx, e);
  if (!is_reference)
    e = u.nodes.rvalue(cx, e);
  if (e == Bad)
    return Bad;
  if (!target || (!target->isRecord() && !(target->isVoid() && !is_reference)))
    return cx.fail(loc, "invalid target type '" + u.print(type) + "' for dynamic_cast");
  if (target->isRecord() && !u.nodes.requireComplete(cx, target, loc))
    return Bad;
  if (type->isLValueReference() && (!cx.node(e).isLValue() || cx.node(e).isXValue()))
    return cx.fail(loc, "dynamic_cast from rvalue to reference type '" + u.print(type) + "'");
  if (is_reference)
    e = u.init.objectOf(cx, e, loc);
  if (e == Bad)
    return Bad;
  const QualType from = is_reference ? cx.typeOf(e) : cx.typeOf(e)->isPointer() ? cx.typeOf(e).element() : QualType();
  if (from && from->isRecord() && !u.nodes.requireComplete(cx, from, loc))
    return Bad;
  if (!from || !from->isRecord())
    return cx.fail(loc, "cannot use dynamic_cast to convert from '" + u.print(cx.typeOf(e)) + "' to '" + u.print(type) +
                            "'");
  if (from.quals() & ~target.quals())
    return cx.fail(loc, "dynamic_cast from '" + u.print(cx.typeOf(e)) + "' to '" + u.print(type) +
                            "' casts away qualifiers");
  // To the class itself or a base it is no run-time operation.
  if (target->isRecord() && (from->record == target->record || u.overloading.isBaseOf(target, from))) {
    if (is_reference)
      return staticCast(cx, e, type, loc, false);
    return u.init.convertCopy(cx, type, e, "casting", loc);
  }
  if (!u.options.rtti && !target->isVoid())
    return cx.fail(loc, "use of dynamic_cast requires -frtti");
  if (!from->record->is_polymorphic)
    return cx.fail(loc, "'" + u.print(from) + "' is not polymorphic");
  const NodeId pointer = is_reference ? u.init.addressOfObject(cx, e, loc) : e;
  NodeId r = u.nodes.add(cx, NodeKind::DynamicCast, u.types.pointerTo(target), loc, pointer);
  if (r == Bad)
    return Bad;
  cx.node(r).extra = is_reference;
  if (!is_reference)
    return r;
  r = u.nodes.dereference(cx, r, loc);
  return type->kind == TypeKind::RValueReference ? asXValue(cx, r) : r;
}

NodeId Operators::namedCast(const Cx &cx, Tok kind, NodeId e, QualType type, SourceLoc loc) {
  if (e == Bad || !type)
    return Bad;
  if (kind == Tok::StaticCast)
    return qualifyValue(cx, staticCast(cx, e, type, loc, false), type);
  if (kind == Tok::DynamicCast)
    return dynamicCast(cx, e, type, loc);
  // [over.over] does not name reinterpret_cast among the contexts whose type selects a function.
  if (kind == Tok::ReinterpretCast && cx.node(e).is(NodeKind::OverloadSet)) {
    const std::span<Decl *const> decls = u.overloading.overloadsOf(cx, e).decls;
    if (!decls.empty() && !u.overloading.onlyFunction(cx, e))
      return cx.failed() ? Bad
                         : cx.fail(loc, "reinterpret_cast cannot resolve overloaded function '" +
                                            std::string(decls[0]->name->name) + "' to type '" + u.print(type) + "'");
    e = resolveName(cx, e);
  } else if (kind == Tok::ReinterpretCast) {
    const QualType from = cx.typeOf(e)->isArray() ? u.types.pointerTo(cx.typeOf(e).element()) : cx.typeOf(e);
    const bool is_reference = type->isReference() && cx.node(e).isLValue() && !cx.typeOf(e)->isFunction();
    if (is_reference ? castsAwayQualifiers(u.types.pointerTo(type.element()), u.types.pointerTo(cx.typeOf(e)))
                     : castsAwayQualifiers(type, from))
      return cx.fail(loc,
                     "reinterpret_cast from '" + u.print(from) + "' to '" + u.print(type) + "' casts away qualifiers");
  }
  const NodeId r = kind == Tok::ConstCast ? constCast(cx, e, type, loc, false) : reinterpretCast(cx, e, type, loc);
  if (r != NodeId::None)
    return r;
  return cx.fail(loc, std::string(spelling(kind)) + " from '" + u.print(cx.typeOf(e)) + "' to '" + u.print(type) +
                          "' is not allowed");
}

bool Operators::checkConstructed(const Cx &cx, QualType type, bool is_empty, SourceLoc loc) {
  if (type->isFunction())
    return cx.failTo(loc, "cannot create object of function type '" + u.print(type) + "'");
  if (type->isArray() && is_empty)
    return cx.failTo(loc, "array types cannot be value-initialized");
  return true;
}

NodeId Operators::construction(const Cx &outer, QualType type, std::span<const NodeId> args, bool is_list,
                               SourceLoc loc) {
  if (!type || std::ranges::find(args, Bad) != args.end())
    return Bad;
  if ((u.init.containsAuto(type) || type->kind == TypeKind::TemplateId) &&
      !u.init.deduceInitialized(outer, type, args, is_list, InitKind::Direct, loc))
    return Bad;
  Cx cx = outer;
  cx.initialized_variable = nullptr;
  NodeId value;
  if (!is_list && args.size() == 1 && !cx.node(args[0]).is(NodeKind::BracedList)) {
    value = castCXX(outer, args[0], type, loc);
  } else if (type->isVoid() && (is_list || args.empty())) {
    if (is_list && !u.init.listOf(cx, args[0]).empty())
      return cx.fail(loc, "illegal initializer type 'void'");
    return u.nodes.toVoid(cx, u.nodes.constant(cx, 0, u.types.intType(), loc));
  } else if (!checkConstructed(cx, type, !is_list && args.empty(), loc)) {
    return Bad;
  } else {
    value = is_list ? u.init.initialize(cx, type, args[0], InitKind::Direct, loc)
                    : u.init.initializeDirect(cx, type, args, loc);
    value = type->isReference() ? u.init.referTo(cx, value, loc) : qualifyValue(cx, value, type);
  }
  return value;
}
} // namespace lamvil::front
