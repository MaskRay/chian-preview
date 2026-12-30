//===- TypeTraits.cpp - What the library asks the compiler about types ----===//
#include "Parse/TypeTraits.h"
#include "Parse/Templates.h"

namespace lamvil::hir {
namespace {
enum class Trait : uint8_t {
#define TRAIT(id, name, count) id,
#include "Front/TypeTraits.def"
};
struct TraitInfo {
  std::string_view name;
  Trait id;
  // How many types there are; 0: one or more.
  uint8_t count;
};
} // namespace

constexpr TraitInfo infos[] = {
#define TRAIT(id, name, count) {name, Trait::id, count},
#define SECOND_NAME TRAIT
#include "Front/TypeTraits.def"
};
constexpr std::string_view transform_names[] = {
    "__add_lvalue_reference",
    "__add_pointer",
    "__add_rvalue_reference",
    "__decay",
    "__make_signed",
    "__make_unsigned",
    "__remove_all_extents",
    "__remove_const",
    "__remove_cv",
    "__remove_cvref",
    "__remove_extent",
    "__remove_pointer",
    "__remove_reference",
    "__remove_reference_t",
    "__remove_volatile",
    "__underlying_type",
};

static const TraitInfo *findTrait(std::string_view name) {
  if (!name.starts_with("__"))
    return nullptr;
  for (const TraitInfo &i : infos)
    if (i.name == name)
      return &i;
  return nullptr;
}

static bool isTransform(std::string_view name) {
  return name.starts_with("__") &&
         std::find(std::begin(transform_names), std::end(transform_names), name) != std::end(transform_names);
}

bool isTraitName(std::string_view name) {
  return findTrait(name) || isTransform(name) || name == "__make_integer_seq" || name == "__type_pack_element";
}

bool Parser::isTypeTrait(std::string_view name) { return findTrait(name); }

// The name of a type that is made of another one: __remove_cv(T).
bool Parser::isTypeTransform(const Token *p) const {
  return p->is(Tok::Identifier) && p[1].is(Tok::LParen) && isTransform(p->ident->name);
}

QualType Parser::parseTypeTransform() {
  const SourceLoc loc = t->loc;
  const std::string_view name = t->ident->name;
  const Token *const start = t, *const end = afterBracket(t + 1);
  if (isDependent(t + 2, end - 1)) {
    t = end;
    return types.dependentTokens(encodedText(start, end));
  }
  next(), next();
  const bool outer_end = std::exchange(is_greater_end, false);
  QualType type = parseTypeName();
  is_greater_end = outer_end;
  expect(Tok::RParen);
  if (failed())
    return types.intType();
  const bool is_referable = !type->isVoid() && !(type->isFunction() && (type->method_quals || type->ref_qualifier));
  auto without_reference = [&] { return type->isReference() ? type.element() : type; };
  if (name == "__add_lvalue_reference" || name == "__add_rvalue_reference")
    return is_referable ? types.referenceTo(type, name == "__add_rvalue_reference") : type;
  if (name == "__add_pointer")
    return is_referable || type->isVoid() ? types.pointerTo(without_reference()) : type;
  if (name.starts_with("__remove_reference"))
    return without_reference();
  if (name == "__remove_cv")
    return types.unqualified(type);
  if (name == "__remove_const" || name == "__remove_volatile") {
    // Those of an array are those of its elements.
    QualType element = type;
    while (element->isArray())
      element = element.element().with(element.quals());
    const unsigned quals = element.quals() & ~(name == "__remove_const" ? QualType::Const : QualType::Volatile);
    return types.qualified(types.unqualified(type), quals);
  }
  if (name == "__remove_cvref")
    return types.unqualified(without_reference());
  if (name == "__remove_pointer")
    return type->isPointer() ? type.element() : type;
  if (name == "__remove_extent")
    return type->isArray() ? types.qualified(type.element(), type.quals()) : type;
  if (name == "__remove_all_extents") {
    while (type->isArray())
      type = types.qualified(type.element(), type.quals());
    return type;
  }
  if (name == "__decay") {
    type = without_reference();
    if (type->isArray())
      return types.pointerTo(types.qualified(type.element(), type.quals()));
    return type->isFunction() ? (is_referable ? types.pointerTo(type) : type) : type.unqualified();
  }
  if (name == "__underlying_type") {
    if (type->isEnum() && isComplete(type))
      return underlying(type);
    fail(loc, "'" + print(type) + "' is no enumeration");
    return types.intType();
  }
  if (!type->isInteger() || type->isBool()) {
    fail(loc, "'" + print(type) + "' has no " + std::string(name.substr(7)) + " type");
    return types.intType();
  }
  // The first type of the size, also if the underlying one is long long.
  const bool is_signed = name == "__make_signed";
  return (type->isEnum() ? types.integer(sizeOf(type), is_signed) : types.corresponding(type.unqualified(), is_signed))
      .with(type.quals());
}

//===----------------------------------------------------------------------===//
// What can be done with values of types
//===----------------------------------------------------------------------===//

// An expression with the type, as std::declval gives it.
NodeId Parser::valueOfType(QualType type, SourceLoc loc) {
  const bool is_lvalue = type->isLValueReference();
  if (type->isReference())
    type = type.element();
  if (type->isVoid())
    return toVoid(constant(0, types.intType(), loc));
  NodeId object = add(NodeKind::Deref, type, loc, opaque(types.pointerTo(type), loc));
  node(object).flags |= Node::LValue;
  return is_lvalue || type->isFunction() ? object : toXValue(object, loc);
}

bool Parser::isDestructible(QualType type) {
  while (type->isArray() && !type->is_unbounded)
    type = type.element();
  if (type->isReference())
    return true;
  if (type->isVoid() || type->isFunction() || type->isArray())
    return false;
  if (!type->isRecord())
    return true;
  return completeRecord(*type->record) && type->record->destructor && !type->record->destructor->is_deleted &&
         type->record->destructor->access == Access::Public;
}

// Whether the reference binds an object of the type itself, or what a conversion function refers to.
bool Parser::bindsDirectly(QualType type, QualType from, bool with_explicit, SourceLoc loc) {
  const UnevaluatedGuard guard(*this);
  const NodeId e = valueOfType(from, loc);
  if (isReferenceRelated(type.element(), typeOf(e)))
    return from->isReference();
  if (!typeOf(e)->isRecord())
    return false;
  Conversion c = userConversion(e, type, with_explicit);
  if (!c && type->isLValueReference() && type.element().isConst())
    c = userConversion(e, types.referenceTo(type.element(), true), with_explicit);
  return c.function && c.function->type.element()->isReference() &&
         isReferenceRelated(type.element(), c.function->type.element().element());
}

// Whether T(args...) or a conversion works; `is_trivial` and `is_noexcept`: how. `other`: the types of the
// arguments.
bool Parser::isConstructible(QualType type, std::span<const QualType> other, bool is_conversion, bool &is_trivial,
                             bool &is_noexcept, SourceLoc loc) {
  is_trivial = is_noexcept = false;
  if (type->isVoid() || type->isFunction() || (type->isArray() && type->is_unbounded))
    return false;
  if (!isDestructible(type))
    return false;
  QualType element = type;
  while (element->isArray())
    element = element.element();
  if (element->isRecord() && (!completeRecord(*element->record) || element->record->is_abstract))
    return false;
  if (failed() || (type->isArray() && !other.empty() && options.lang.standard < LangOptions::CXX20))
    return false;
  Trial trial(*this);
  const UnevaluatedGuard guard(*this);
  ScopeGuard scope_guard(*this);
  const uint32_t start = body->nodes.size();
  std::vector<NodeId> args;
  for (QualType o : other)
    args.push_back(valueOfType(o, loc));
  const uint32_t first = body->nodes.size();
  is_trivial = true;
  bool throws = false;
  if (is_conversion) {
    convertCopy(type, args[0], "converting to", loc);
  } else if (element->isRecord() && !type->isReference()) {
    if (type->isArray() && !args.empty()) {
      initializeDirect(type, args, loc);
    } else {
      std::vector<Decl *> constructors;
      constructorsOf(*element->record, args.size(), /*with_explicit=*/true, constructors);
      Function *f = nullptr;
      // The members of an aggregate, or an explicit conversion function.
      if ((element->record->is_aggregate && args.size() > 0 && options.lang.standard >= LangOptions::CXX20) ||
          (args.size() == 1 && typeOf(args[0])->isRecord() && typeOf(args[0])->record != element->record)) {
        std::vector<Candidate> candidates;
        addCandidates(constructors, NodeId::None, args, {}, true, candidates);
        if (!failed() && std::all_of(candidates.begin(), candidates.end(), [&](const Candidate &c) {
              return args.size() == 1 && c.conversions[0].kind == Conversion::User;
            })) {
          is_trivial = false;
          initializeDirect(type, args, loc);
        }
      }
      if (is_trivial && !failed())
        f = resolve(constructors, NodeId::None, args, {}, /*with_explicit=*/true, "", loc);
      if (f && noteUse(*f, loc)) {
        is_trivial = f->is_trivial && element->record->has_trivial_destructor;
        throws = !isNoexcept(*f);
        constructWith(*f, element, args, loc);
      }
    }
  } else if (args.empty()) {
    if (type->isReference())
      fail(loc, "a reference has no default value");
  } else {
    initializeDirect(type, args, loc);
  }
  if (!failed()) {
    is_noexcept =
        !throws && !throwsSince(start) &&
        (type->isReference() || !element->isRecord() || is_conversion || isNoexcept(*element->record->destructor));
    if (!element->isRecord() || type->isReference())
      for (uint32_t i = first; i != body->nodes.size(); ++i)
        is_trivial &= !node(NodeId(i)).is(NodeKind::Call) && !node(NodeId(i)).is(NodeKind::Construct);
  }
  return trial.succeed();
}

bool Parser::isAssignable(QualType to, QualType from, bool &is_trivial, bool &is_noexcept, SourceLoc loc) {
  is_trivial = is_noexcept = false;
  if (to->isVoid() || from->isVoid())
    return false;
  Trial trial(*this);
  const UnevaluatedGuard guard(*this);
  ScopeGuard scope_guard(*this);
  const uint32_t start = body->nodes.size();
  NodeId a = valueOfType(to, loc), b = valueOfType(from, loc);
  if (typeOf(a)->isRecord()) {
    Record &r = *typeOf(a)->record;
    if (completeRecord(r)) {
      std::vector<Decl *> found;
      if (Decl *d = lookupMember(r, specialName("operator=")))
        collectOverloads(d, found);
      Function *f = failed() ? nullptr : resolve(found, a, {&b, 1}, {}, false, "operator=", loc);
      if (f) {
        buildCall(*f, a, {&b, 1}, loc);
        is_trivial = f->is_trivial;
      }
    } else if (!failed()) {
      fail(loc, "incomplete type");
    }
  } else if (!node(a).isLValue() || node(a).isXValue()) {
    fail(loc, "expression is not assignable");
  } else {
    const uint32_t first = body->nodes.size();
    assignCXX(a, b, loc);
    is_trivial = true;
    for (uint32_t i = first; i != body->nodes.size(); ++i)
      is_trivial &= !node(NodeId(i)).is(NodeKind::Call);
  }
  is_noexcept = !failed() && !throwsSince(start);
  return trial.succeed();
}

// Whether two objects are equal only if their bytes are.
static bool hasUniqueRepresentation(QualType t, bool needs_copy = true) {
  while (t->isArray())
    t = t.element();
  if (t->isInteger() || t->isPointer() || t->isMemberPointer())
    return true;
  if (!t->isRecord() || (needs_copy && !t->record->is_trivially_copyable))
    return false;
  const Record &r = *t->record;
  uint64_t bits = 0;
  for (const BaseClass &b : r.bases) {
    if (!b.record->is_empty && !hasUniqueRepresentation(b.record->type, needs_copy))
      return false;
    bits += b.record->is_empty ? 0 : 8 * b.record->size;
  }
  for (const Field *f : r.fields) {
    if (f->is_bit_field && !f->name)
      continue;
    if (f->is_no_unique_address && f->type->isRecord() && f->type->record->is_empty)
      continue;
    if (!f->type->isReference() && !hasUniqueRepresentation(f->type, needs_copy))
      return false;
    const uint64_t size = f->is_bit_field ? f->bit_width : 8 * sizeOf(f->type);
    if (r.is_union && size != 8 * r.size)
      return false;
    bits = r.is_union ? size : bits + size;
  }
  return bits == 8 * r.size && !r.is_empty;
}

// Whether a == a calls no function of the user.
bool Parser::isEqualityDefaulted(QualType type, SourceLoc loc) {
  Trial trial(*this);
  const UnevaluatedGuard guard(*this);
  const NodeId a = valueOfType(types.referenceTo(type.with(QualType::Const), false), loc);
  const NodeId e = binaryOperator(Tok::EqualEqual, a, a, loc);
  bool result = type->isEnum();
  if (!failed() && node(e).is(NodeKind::Call)) {
    const Node &pointer = node(node(e).a);
    const Node &callee = pointer.is(NodeKind::Decay) ? node(pointer.a) : pointer;
    const Function *f = callee.is(NodeKind::DeclRef) && callee.decl->kind == DeclKind::Function
                            ? static_cast<const Function *>(callee.decl)
                            : nullptr;
    result = f && f->is_defaulted;
    if (result) {
      const QualType p = f->type->params[0];
      result = (p->isReference() || !type->isRecord() || type->record->is_trivially_copyable) &&
               isSame(types.unqualified(p->isReference() ? p.element() : p), type);
    }
  }
  return trial.succeed() && result;
}

bool Parser::isEqualityOfParts(QualType type, SourceLoc loc) {
  while (type->isArray())
    type = type.element();
  if (type->isReference())
    return false;
  if (type->isEnum())
    return isEqualityDefaulted(type.unqualified(), loc);
  if (!type->isRecord())
    return true;
  const Record &r = *type->record;
  if (r.is_union || r.is_lambda)
    return r.is_lambda && !r.has_capture;
  return isEqualityDefaulted(type.unqualified(), loc) &&
         std::all_of(r.bases.begin(), r.bases.end(),
                     [&](const BaseClass &b) { return isEqualityOfParts(b.record->type, loc); }) &&
         std::all_of(r.fields.begin(), r.fields.end(), [&](const Field *f) { return isEqualityOfParts(f->type, loc); });
}

// That of C++26: moving an object is copying its bytes and forgetting the old one.
bool Parser::isRelocatable(QualType type) {
  while (type->isArray())
    type = type.element();
  if (!type->isRecord())
    return type->isScalar() || type->isVector();
  const Record &r = *type->record;
  for (const BaseClass &b : r.bases)
    if (b.is_virtual || !isRelocatable(b.record->type))
      return false;
  for (const Field *f : r.fields)
    if (!f->type->isReference() && !isRelocatable(f->type))
      return false;
  if (!r.destructor || r.destructor->is_deleted || !r.destructor->is_defaulted)
    return false;
  bool is_users = false;
  for (const char *name : {"{ctor}", "operator="})
    for (const Decl *d = r.members.findKnown(specialName(name)); d; d = d->next)
      if (d->kind == DeclKind::Function)
        if (const auto &f = *static_cast<const Function *>(d);
            f.special != SpecialMember::None && f.special != SpecialMember::DefaultConstructor)
          is_users |= !f.is_implicit;
  if (r.is_union && !is_users && r.destructor->is_implicit)
    return true;
  for (const SpecialMember kind : {SpecialMember::MoveConstructor, SpecialMember::MoveAssignment}) {
    const Function *f = selectSpecial(r, kind, false);
    if (!f || f->is_deleted || !f->is_defaulted)
      return false;
  }
  return true;
}

static bool isBitwiseCloneable(QualType type) {
  while (type->isArray())
    type = type.element();
  if (!type->isRecord())
    return isComplete(type);
  const Record &r = *type->record;
  return r.is_complete &&
         std::all_of(r.fields.begin(), r.fields.end(), [](const Field *f) { return isBitwiseCloneable(f->type); }) &&
         std::all_of(r.bases.begin(), r.bases.end(),
                     [](const BaseClass &b) { return isBitwiseCloneable(b.record->type); });
}

static bool isLayoutCompatible(QualType a, QualType b) {
  if (a->canonical == b->canonical)
    return true;
  if (a->isEnum() && b->isEnum())
    return a->enumeration->underlying->canonical == b->enumeration->underlying->canonical;
  if (!a->isRecord() || !b->isRecord())
    return false;
  const Record &r = *a->record, &s = *b->record;
  if (!r.is_standard_layout || !s.is_standard_layout || r.is_union != s.is_union || r.fields.size() != s.fields.size())
    return false;
  // At most one class of a hierarchy has fields.
  for (size_t i = 0; i != r.fields.size(); ++i) {
    const Field &f = *r.fields[i], &g = *s.fields[i];
    if (f.is_bit_field != g.is_bit_field || f.bit_width != g.bit_width || !isLayoutCompatible(f.type, g.type))
      return false;
  }
  return r.bases.empty() && s.bases.empty();
}

//===----------------------------------------------------------------------===//
// Traits
//===----------------------------------------------------------------------===//

NodeId Parser::parseTypeTrait() {
  const SourceLoc loc = t->loc;
  const TraitInfo &info = *findTrait(t->ident->name);
  next(), next();
  std::vector<QualType> args;
  const bool outer_end = std::exchange(is_greater_end, false);
  do {
    parseExpandable(args, [&] { return parseTypeName(); });
    // The second operand is an expression.
    if (info.id == Trait::ArrayExtent && !failed() && accept(Tok::Comma)) {
      __int128 index = 0;
      NodeId e = parseAssignment();
      if (!failed() && !constantInteger(e, index))
        fail(loc, "expected a constant expression");
      QualType type = args.empty() ? types.intType() : args[0];
      for (; index && type->isArray(); --index)
        type = type.element();
      is_greater_end = outer_end;
      expect(Tok::RParen);
      return constant(type->isArray() && !type->is_unbounded ? type->count : 0, types.sizeType(), loc);
    }
  } while (!failed() && accept(Tok::Comma));
  is_greater_end = outer_end;
  expect(Tok::RParen);
  if (!failed() && (info.count ? args.size() != info.count : args.empty()))
    fail(loc, "wrong number of types for '" + std::string(info.name) + "'");
  if (failed())
    return errorNode(loc);
  const QualType a = args[0], b = args.size() > 1 ? args[1] : a;
  QualType element = a;
  while (element->isArray())
    element = element.element();
  const auto rest = std::span<const QualType>(args).subspan(1);
  bool is_trivial = false, is_noexcept = false, value = false;
  // Those that look into a class need its definition.
  auto need_record = [&]() -> const Record * {
    if (!element->isRecord())
      return nullptr;
    if (!element->record->is_union || !element->record->is_complete)
      requireComplete(element, loc);
    return failed() ? nullptr : element->record;
  };
  auto has_only_trivial = [](const Record &r, SpecialMember kind) {
    return (r.trivial_members & bitOf(kind)) && !(r.nontrivial_members & bitOf(kind));
  };
  auto is_pod = [&](const Record &r) {
    return options.lang.standard < LangOptions::CXX11 ? r.is_pod : isTrivial(r) && r.is_standard_layout;
  };
  switch (info.id) {
  case Trait::Same:
    value = isSame(a, b);
    break;
  case Trait::BaseOf:
    value = a->isRecord() && b->isRecord() &&
            (a->canonical == b->canonical ||
             (!a->record->is_union && !b->record->is_union && requireComplete(b, loc) && isBaseOf(a, b)));
    break;
  case Trait::VirtualBaseOf:
    if (a->isRecord() && b->isRecord() && requireComplete(b, loc))
      for (const VirtualBase &v : b->record->virtual_bases)
        value |= v.record == a->record;
    break;
  case Trait::Void:
    value = a->isVoid();
    break;
  case Trait::Integral:
    value = a->isBuiltinInteger();
    break;
  case Trait::FloatingPoint:
    value = a->isFloat();
    break;
  case Trait::Arithmetic:
    value = a->isBuiltinInteger() || a->isFloat();
    break;
  case Trait::Fundamental:
    value = a->isBuiltinInteger() || a->isFloat() || a->isVoid() || a->isNullPtr();
    break;
  case Trait::Compound:
    value = !(a->isBuiltinInteger() || a->isFloat() || a->isVoid() || a->isNullPtr());
    break;
  case Trait::Scalar:
    value = a->isScalar() && !a->isReference() && !a->isComplex();
    break;
  case Trait::Object:
    value = !a->isReference() && !a->isFunction() && !a->isVoid();
    break;
  case Trait::Array:
    value = a->isArray() && (a->is_unbounded || a->count || !a->args.empty());
    break;
  case Trait::BoundedArray:
    value = a->isArray() && !a->is_unbounded && a->count;
    break;
  case Trait::UnboundedArray:
    value = a->isArray() && a->is_unbounded;
    break;
  case Trait::ArrayRank:
  case Trait::ArrayExtent: {
    unsigned rank = 0;
    for (QualType e = a; e->isArray(); e = e.element())
      ++rank;
    return constant(rank, types.sizeType(), loc);
  }
  case Trait::Pointer:
    value = a->isPointer();
    break;
  case Trait::Reference:
    value = a->isReference();
    break;
  case Trait::LValueReference:
    value = a->isLValueReference();
    break;
  case Trait::RValueReference:
    value = a->kind == TypeKind::RValueReference;
    break;
  case Trait::MemberPointer:
    value = a->isMemberPointer();
    break;
  case Trait::MemberObjectPointer:
    value = a->isMemberPointer() && !a.element()->isFunction();
    break;
  case Trait::MemberFunctionPointer:
    value = a->isMemberPointer() && a.element()->isFunction();
    break;
  case Trait::Function:
    value = a->isFunction();
    break;
  case Trait::Const:
    value = isTopConst(a);
    break;
  case Trait::Volatile:
    value = element.isVolatile() || a.isVolatile();
    break;
  case Trait::Signed:
    value = a->isFloat() || (a->isBuiltinInteger() && isSigned(a));
    break;
  case Trait::Unsigned:
    value = a->isBuiltinInteger() && !isSigned(a);
    break;
  case Trait::Enum:
    value = a->isEnum();
    break;
  case Trait::ScopedEnum:
    value = a->isEnum() && a->enumeration->is_scoped;
    break;
  case Trait::Class:
    value = a->isRecord() && !a->record->is_union;
    break;
  case Trait::Union:
    value = a->isRecord() && a->record->is_union;
    break;
  case Trait::CompleteType:
    value = (!a->isRecord() || completeRecord(*a->record)) && isComplete(a);
    break;
  case Trait::Empty:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->is_empty && !r->is_union;
    break;
  case Trait::Polymorphic:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->is_polymorphic;
    break;
  case Trait::Abstract:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->is_abstract;
    break;
  case Trait::Final:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->is_final;
    break;
  case Trait::Aggregate:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->is_aggregate;
    value |= a->isArray();
    break;
  case Trait::StandardLayout:
    if (const Record *r = need_record())
      value = r->is_standard_layout;
    else
      value = !failed() && element->isScalar() && !element->isReference();
    break;
  case Trait::TriviallyCopyable:
    if (const Record *r = need_record())
      value = r->is_trivially_copyable;
    else
      value = !failed() && element->isScalar() && !element->isReference();
    break;
  case Trait::Trivial:
  case Trait::Pod:
    if (const Record *r = need_record())
      value = info.id == Trait::Pod
                  ? is_pod(*r)
                  : r->is_trivially_copyable && has_only_trivial(*r, SpecialMember::DefaultConstructor);
    else
      value = !failed() && element->isScalar() && !element->isReference();
    break;
  case Trait::LiteralType:
    if (const Record *r = need_record())
      value = r->is_literal;
    else
      value = !failed();
    break;
  case Trait::UniqueRepresentation:
    need_record();
    value = !failed() && !element->isVoid() && hasUniqueRepresentation(element);
    break;
  case Trait::VirtualDestructor:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->destructor && r->destructor->is_virtual;
    break;
  case Trait::HasTrivialConstructor:
  case Trait::HasTrivialCopy:
  case Trait::HasTrivialMove:
  case Trait::HasTrivialAssign:
  case Trait::HasTrivialMoveAssign:
  case Trait::HasNothrowConstructor:
  case Trait::HasNothrowCopy:
  case Trait::HasNothrowAssign:
  case Trait::HasNothrowMoveAssign: {
    const bool is_nothrow = info.id == Trait::HasNothrowConstructor || info.id == Trait::HasNothrowCopy ||
                            info.id == Trait::HasNothrowAssign || info.id == Trait::HasNothrowMoveAssign;
    const bool is_assign = info.id == Trait::HasTrivialAssign || info.id == Trait::HasNothrowAssign;
    const bool is_copy = info.id == Trait::HasTrivialCopy || info.id == Trait::HasNothrowCopy;
    if (is_assign && isTopConst(a))
      break;
    if (const Record *r = need_record()) {
      const SpecialMember kind = info.id == Trait::HasTrivialConstructor || info.id == Trait::HasNothrowConstructor
                                     ? SpecialMember::DefaultConstructor
                                 : is_copy                          ? SpecialMember::CopyConstructor
                                 : is_assign                        ? SpecialMember::CopyAssignment
                                 : info.id == Trait::HasTrivialMove ? SpecialMember::MoveConstructor
                                                                    : SpecialMember::MoveAssignment;
      value = is_pod(*r) || (!(a->isArray() && (is_copy || is_assign)) && has_only_trivial(*r, kind));
      if (value || !is_nothrow || (a->isArray() && (is_copy || is_assign)))
        break;
      const bool is_constructor = is_copy || kind == SpecialMember::DefaultConstructor;
      bool throws = false;
      for (const Decl *d = r->members.findKnown(specialName(is_constructor ? "{ctor}" : "operator=")); d; d = d->next)
        if (d->kind == DeclKind::Function && static_cast<const Function *>(d)->special == kind) {
          value = true;
          throws |= !isNoexcept(*static_cast<const Function *>(d)) ||
                    static_cast<const Function *>(d)->type->params.size() > size_t(is_copy);
        }
      value &= !throws;
    } else {
      value = !failed() && (element->isScalar() || element->isVector()) && !(element->isReference() && !is_copy);
    }
    break;
  }
  case Trait::HasTrivialDestructor:
  case Trait::TriviallyDestructible:
    if (const Record *r = need_record())
      value = (r->trivial_members & bitOf(SpecialMember::Destructor)) &&
              (info.id == Trait::HasTrivialDestructor || isDestructible(a));
    else
      value = !failed() && (a->isReference() || isDestructible(a));
    break;
  case Trait::TriviallyRelocatable:
  case Trait::CanPassInRegisters:
    if (const Record *r = need_record())
      value = r->is_passed_as_bytes && (info.id == Trait::TriviallyRelocatable || !a.quals());
    else if (info.id == Trait::CanPassInRegisters)
      fail(loc, "'" + print(a) + "' is no class");
    else
      value = !failed() && !element->isReference() && !element->isFunction() && isComplete(element);
    break;
  case Trait::CppTriviallyRelocatable:
    need_record();
    value = !failed() && !a->is_variable && !element->isReference() && isRelocatable(element);
    break;
  case Trait::BitwiseCloneable:
    need_record();
    value = !failed() && isBitwiseCloneable(element);
    break;
  case Trait::TriviallyEqualityComparable:
    need_record();
    value = !failed() && !a->isArray() && !a->isReference() && isComplete(a) && isEqualityOfParts(a, loc) &&
            (a->isEnum() || hasUniqueRepresentation(a, /*needs_copy=*/false));
    break;
  case Trait::Destructible:
    value = isDestructible(a);
    break;
  case Trait::NothrowDestructible:
    value = isDestructible(a) && (!element->isRecord() || isNoexcept(*element->record->destructor));
    break;
  case Trait::Constructible:
    value = isConstructible(a, rest, false, is_trivial, is_noexcept, loc);
    break;
  case Trait::NothrowConstructible:
    value = isConstructible(a, rest, false, is_trivial, is_noexcept, loc) && is_noexcept;
    break;
  case Trait::TriviallyConstructible:
    value = isConstructible(a, rest, false, is_trivial, is_noexcept, loc) && is_trivial;
    break;
  case Trait::Assignable:
    value = isAssignable(a, b, is_trivial, is_noexcept, loc);
    break;
  case Trait::NothrowAssignable:
    value = isAssignable(a, b, is_trivial, is_noexcept, loc) && is_noexcept;
    break;
  case Trait::TriviallyAssignable:
    value = isAssignable(a, b, is_trivial, is_noexcept, loc) && is_trivial;
    break;
  case Trait::Convertible:
  case Trait::NothrowConvertible:
    if (a->isVoid() || b->isVoid())
      value = a->isVoid() && b->isVoid();
    else
      value = !b->isFunction() && !b->isArray() && isConstructible(b, {&a, 1}, true, is_trivial, is_noexcept, loc) &&
              (info.id == Trait::Convertible || is_noexcept);
    break;
  case Trait::ReferenceConvertsFromTemporary:
  case Trait::ReferenceConstructsFromTemporary:
  case Trait::ReferenceBindsToTemporary:
    if (a->isReference() && !a.element()->isFunction() &&
        isConstructible(a, {&b, 1}, info.id == Trait::ReferenceConvertsFromTemporary, is_trivial, is_noexcept, loc)) {
      if (!bindsDirectly(a, b, info.id != Trait::ReferenceConvertsFromTemporary, loc)) {
        value = true;
      } else if (info.id != Trait::ReferenceBindsToTemporary && !b->isReference()) {
        const QualType from = types.pointerTo(b);
        value = isConstructible(types.pointerTo(a.element()), {&from, 1}, false, is_trivial, is_noexcept, loc);
      }
    }
    break;
  case Trait::LayoutCompatible:
    for (QualType x : {a, b})
      if (x->isRecord() && !requireComplete(x, loc))
        return errorNode(loc);
    value = isLayoutCompatible(a, b);
    break;
  case Trait::InterconvertibleBaseOf:
    value = a->isRecord() && b->isRecord() && !a->record->is_union && !b->record->is_union && requireComplete(b, loc) &&
            (a->canonical == b->canonical || (b->record->is_standard_layout && isBaseOf(a, b)));
    break;
  case Trait::DataSize:
    if (!requireComplete(a, loc))
      return errorNode(loc);
    return constant(a->isRecord() ? a->record->data_size : sizeOf(a), types.sizeType(), loc);
  case Trait::ImplicitLifetime:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->is_aggregate
                  ? r->destructor && r->destructor->is_defaulted
                  : r->has_trivial_destructor && (r->has_trivial_default_constructor || r->is_trivially_copyable);
    else
      value = !failed() && (a->isArray() || (a->isScalar() && !a->isReference()));
    break;
  }
  if (failed())
    return errorNode(loc);
  return constant(value, types.get(TypeKind::Bool), loc);
}
} // namespace lamvil::hir
