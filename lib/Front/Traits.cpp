//===- Traits.cpp - What the library asks the compiler about types --------===//
#include "Front/Unit.h"

namespace lamvil::front {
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

int Traits::traitNamed(std::string_view name) {
  if (!name.starts_with("__"))
    return -1;
  const auto *i = std::ranges::find(infos, name, &TraitInfo::name);
  return i == std::end(infos) ? -1 : int(i - infos);
}

int Traits::transformNamed(std::string_view name) {
  if (!name.starts_with("__"))
    return -1;
  const auto *i = std::ranges::find(transform_names, name);
  return i == std::end(transform_names) ? -1 : int(i - transform_names);
}

static bool isReferable(QualType type) {
  return !type->isVoid() && !(type->isFunction() && (type->method_quals || type->ref_qualifier));
}

QualType Traits::decay(QualType type) {
  if (type->isReference())
    type = type.element();
  if (type->isArray())
    return u.types.pointerTo(u.types.qualified(type.element(), type.quals()));
  return type->isFunction() ? (isReferable(type) ? u.types.pointerTo(type) : type) : type.unqualified();
}

QualType Traits::transform(const Cx &cx, uint16_t transform, QualType type, SourceLoc loc) {
  if (!type)
    return {};
  const std::string_view name = transform_names[transform];
  const bool is_referable = isReferable(type);
  auto without_reference = [&] { return type->isReference() ? type.element() : type; };
  if (name == "__add_lvalue_reference" || name == "__add_rvalue_reference")
    return is_referable ? u.types.referenceTo(type, name == "__add_rvalue_reference") : type;
  if (name == "__add_pointer")
    return is_referable || type->isVoid() ? u.types.pointerTo(without_reference()) : type;
  if (name.starts_with("__remove_reference"))
    return without_reference();
  if (name == "__remove_cv")
    return u.types.unqualified(type);
  if (name == "__remove_const" || name == "__remove_volatile") {
    // Those of an array are those of its elements.
    QualType element = type;
    while (element->isArray())
      element = element.element().with(element.quals());
    const unsigned quals = element.quals() & ~(name == "__remove_const" ? QualType::Const : QualType::Volatile);
    return u.types.qualified(u.types.unqualified(type), quals);
  }
  if (name == "__remove_cvref")
    return u.types.unqualified(without_reference());
  if (name == "__remove_pointer")
    return type->isPointer() ? type.element() : type;
  if (name == "__remove_extent")
    return type->isArray() ? u.types.qualified(type.element(), type.quals()) : type;
  if (name == "__remove_all_extents") {
    while (type->isArray())
      type = u.types.qualified(type.element(), type.quals());
    return type;
  }
  if (name == "__decay")
    return decay(type);
  if (name == "__underlying_type") {
    if (type->isEnum() && u.nodes.tryComplete(type))
      return underlying(type);
    cx.fail(loc, "'" + u.print(type) + "' is no enumeration");
    return {};
  }
  if (!type->isInteger() || type->isBool()) {
    cx.fail(loc, "'" + u.print(type) + "' has no " + std::string(name.substr(7)) + " type");
    return {};
  }
  // The first type of the size, also if the underlying one is long long.
  const bool is_signed = name == "__make_signed";
  return (type->isEnum() ? u.types.integer(sizeOf(type), is_signed)
                         : u.types.corresponding(type.unqualified(), is_signed))
      .with(type.quals());
}

//===----------------------------------------------------------------------===//
// What can be done with values of types
//===----------------------------------------------------------------------===//

NodeId Traits::valueOfType(const Cx &cx, QualType type, SourceLoc loc) {
  const bool is_lvalue = type->isLValueReference();
  if (type->isReference())
    type = type.element();
  if (type->isVoid())
    return u.nodes.toVoid(cx, u.nodes.constant(cx, 0, u.types.intType(), loc));
  const NodeId object = u.nodes.add(cx, NodeKind::Deref, type, loc, u.nodes.opaque(cx, u.types.pointerTo(type), loc));
  cx.node(object).flags |= Node::LValue;
  return is_lvalue || type->isFunction() ? object : u.init.toXValue(cx, object, loc);
}

bool Traits::isDestructible(QualType type) {
  while (type->isArray() && !type->is_unbounded)
    type = type.element();
  if (type->isReference())
    return true;
  if (type->isVoid() || type->isFunction() || type->isArray())
    return false;
  if (!type->isRecord())
    return true;
  return u.decls.complete(as<Class>(*type->record)) && type->record->destructor &&
         !type->record->destructor->is_deleted && type->record->destructor->access == Access::Public;
}

bool Traits::bindsDirectly(const Cx &outer, QualType type, QualType from, bool with_explicit, SourceLoc loc) {
  const UnevaluatedOperand operand(u.operators, outer);
  const Cx &cx = operand.cx;
  const NodeId e = valueOfType(cx, from, loc);
  if (u.overloading.isReferenceRelated(type.element(), cx.typeOf(e)))
    return from->isReference();
  if (!cx.typeOf(e)->isRecord())
    return false;
  Conversion c = u.overloading.userConversion(cx, e, type, with_explicit);
  if (!c && type->isLValueReference() && type.element().isConst())
    c = u.overloading.userConversion(cx, e, u.types.referenceTo(type.element(), true), with_explicit);
  return c.function && c.function->type.element()->isReference() &&
         u.overloading.isReferenceRelated(type.element(), c.function->type.element().element());
}

bool Traits::isConstructible(const Cx &outer, QualType type, std::span<const QualType> other, bool is_conversion,
                             bool &is_trivial, bool &is_noexcept, SourceLoc loc) {
  is_trivial = is_noexcept = false;
  if (type->isVoid() || type->isFunction() || (type->isArray() && type->is_unbounded))
    return false;
  if (!isDestructible(type))
    return false;
  QualType element = type;
  while (element->isArray())
    element = element.element();
  if (element->isRecord() && (!u.decls.complete(as<Class>(*element->record)) || element->record->is_abstract))
    return false;
  if (type->isArray() && !other.empty() && !u.since(LangOptions::CXX20))
    return false;
  Attempt trial(outer);
  const UnevaluatedOperand operand(u.operators, trial.cx);
  const Cx &cx = operand.cx;
  const uint32_t start = cx.body().nodes.size();
  SmallVector<NodeId> args;
  for (QualType o : other)
    args.push_back(valueOfType(cx, o, loc));
  const uint32_t first = cx.body().nodes.size();
  is_trivial = true;
  bool throws = false;
  if (is_conversion) {
    u.init.convertCopy(cx, type, args[0], "converting to", loc);
  } else if (element->isRecord() && !type->isReference()) {
    if (type->isArray() && !args.empty()) {
      u.init.initializeDirect(cx, type, args, loc);
    } else {
      SmallVector<Decl *> constructors;
      u.init.constructorsOf(*element->record, constructors);
      Function *f = nullptr;
      bool needs_constructor = true;
      // The members of an aggregate, or an explicit conversion function.
      if ((element->record->is_aggregate && args.size() > 0 && u.since(LangOptions::CXX20)) ||
          (args.size() == 1 && cx.typeOf(args[0])->isRecord() && cx.typeOf(args[0])->record != element->record)) {
        SmallVector<Candidate> candidates;
        u.overloading.addCandidates(cx, constructors, NodeId::None, args, {}, true, candidates);
        const bool converts = std::ranges::all_of(candidates, [&](const Candidate &c) {
          return args.size() == 1 && c.conversions[0].kind == Conversion::User;
        });
        if (!cx.failed() && converts) {
          needs_constructor = false;
          u.init.initializeDirect(cx, type, args, loc);
        }
      }
      if (needs_constructor && !cx.failed())
        f = u.overloading.resolve(cx, constructors, NodeId::None, args, {}, /*with_explicit=*/true, "", loc);
      if (f && u.operators.noteUse(cx, *f, loc)) {
        is_trivial = f->is_trivial;
        throws = !u.decls.isNoexcept(*f);
        u.init.constructWith(cx, *f, element, args, loc);
      }
    }
  } else if (args.empty()) {
    if (type->isReference())
      cx.fail(loc, "a reference has no default value");
  } else {
    u.init.initializeDirect(cx, type, args, loc);
  }
  if (!cx.failed()) {
    is_noexcept = !throws && !u.classes.canAnyThrow(cx.body(), start) &&
                  (type->isReference() || !element->isRecord() || is_conversion ||
                   u.decls.isNoexcept(*element->record->destructor));
    if (element->isRecord() && !type->isReference())
      is_trivial &= element->record->has_trivial_destructor;
    for (uint32_t i = first; i != cx.body().nodes.size() && is_trivial; ++i) {
      const Node &n = cx.node(NodeId(i));
      if (!(n.flags & Node::Unevaluated))
        is_trivial = !n.is(NodeKind::Call) && !n.is(NodeKind::New) &&
                     (!n.is(NodeKind::Construct) || as<Function>(*n.decl).is_trivial);
    }
  }
  return !trial.failed();
}

bool Traits::isAssignable(const Cx &outer, QualType to, QualType from, bool &is_trivial, bool &is_noexcept,
                          SourceLoc loc) {
  is_trivial = is_noexcept = false;
  if (to->isVoid() || from->isVoid())
    return false;
  Attempt trial(outer);
  const UnevaluatedOperand operand(u.operators, trial.cx);
  const Cx &cx = operand.cx;
  const uint32_t start = cx.body().nodes.size();
  const NodeId a = valueOfType(cx, to, loc), b = valueOfType(cx, from, loc);
  if (cx.typeOf(a)->isRecord()) {
    auto &r = as<Class>(*cx.typeOf(a)->record);
    if (u.decls.complete(r)) {
      SmallVector<Decl *> all, found;
      u.lookup.findMembers(cx, r, u.lookup.id_assign, all, loc);
      u.overloading.collectOverloads(all, found);
      Function *f = cx.failed() ? nullptr : u.overloading.resolve(cx, found, a, {&b, 1}, {}, false, "operator=", loc);
      if (f) {
        u.operators.buildCall(cx, *f, a, {&b, 1}, loc);
        is_trivial = f->is_trivial;
      }
    } else if (!cx.failed()) {
      cx.fail(loc, "incomplete type");
    }
  } else if (!cx.node(a).isLValue() || cx.node(a).isXValue()) {
    cx.fail(loc, "expression is not assignable");
  } else {
    const uint32_t first = cx.body().nodes.size();
    u.operators.assignCXX(cx, a, b, loc);
    is_trivial = true;
    for (uint32_t i = first; i != cx.body().nodes.size(); ++i)
      is_trivial &= !cx.node(NodeId(i)).is(NodeKind::Call);
  }
  is_noexcept = !cx.failed() && !u.classes.canAnyThrow(cx.body(), start);
  return !trial.failed();
}

// Returns how many bits of an object are part of its value, or ~0 if equal values can have other bits.
static uint64_t uniqueBits(QualType t, bool needs_copy) {
  if (t->isArray()) {
    const uint64_t bits = uniqueBits(t.element(), needs_copy);
    return bits == ~0ull ? bits : bits * t->count;
  }
  if (t->isBitInt())
    return widthOf(t);
  if (t->isInteger() || t->isPointer() || t->isMemberPointer())
    return 8 * sizeOf(t);
  if (!t->isRecord() || (needs_copy && !t->record->is_trivially_copyable))
    return ~0ull;
  const Record &r = *t->record;
  uint64_t bits = 0;
  for (const BaseClass &b : r.bases) {
    const uint64_t own = b.record->is_empty ? 0 : uniqueBits(b.record->type, needs_copy);
    if (own == ~0ull)
      return own;
    bits += own;
  }
  for (const Field *f : r.fields) {
    if (Classes::isUnnamedBitField(*f) || (f->is_no_unique_address && f->type->isRecord() && f->type->record->is_empty))
      continue;
    uint64_t own = f->type->isReference() ? 64 : uniqueBits(f->type, needs_copy);
    if (own == ~0ull)
      return own;
    // The last bit of `_BitInt(7) i : 8` is padding.
    if (f->is_bit_field)
      own = std::min<uint64_t>(own, f->bit_width);
    if (r.is_union && own != 8 * r.size)
      return ~0ull;
    bits = (r.is_union ? 0 : bits) + own;
  }
  return bits;
}

// Whether two objects are equal only if their bytes are. A member in the tail padding of a base fills it.
static bool hasUniqueRepresentation(QualType t, bool needs_copy = true) {
  while (t->isArray())
    t = t.element();
  return uniqueBits(t, needs_copy) == 8 * sizeOf(t);
}

bool Traits::isEqualityDefaulted(const Cx &outer, QualType type, SourceLoc loc) {
  Attempt trial(outer);
  const UnevaluatedOperand operand(u.operators, trial.cx);
  const Cx &cx = operand.cx;
  const NodeId a = valueOfType(cx, u.types.referenceTo(type.with(QualType::Const), false), loc);
  const NodeId e = u.operators.binaryOperator(cx, Tok::EqualEqual, a, a, loc);
  bool result = type->isEnum();
  if (e != Bad && cx.node(e).is(NodeKind::Call)) {
    const Node &pointer = cx.node(cx.node(e).a);
    const Node &callee = pointer.is(NodeKind::Decay) ? cx.node(pointer.a) : pointer;
    const Function *f =
        callee.is(NodeKind::DeclRef) && callee.decl->kind == DeclKind::Function ? as<Function>(callee.decl) : nullptr;
    result = f && f->is_defaulted;
    if (result) {
      const QualType p = f->type->params[0];
      result = (p->isReference() || !type->isRecord() || type->record->is_trivially_copyable) &&
               u.overloading.isSame(u.types.unqualified(p->isReference() ? p.element() : p), type);
    }
  }
  return !trial.failed() && result;
}

bool Traits::isEqualityOfParts(const Cx &cx, QualType type, SourceLoc loc) {
  while (type->isArray())
    type = type.element();
  if (type->isReference())
    return false;
  if (type->isEnum())
    return isEqualityDefaulted(cx, type.unqualified(), loc);
  if (!type->isRecord())
    return true;
  const Record &r = *type->record;
  if (r.is_union || r.is_lambda)
    return r.is_lambda && !r.has_capture;
  return isEqualityDefaulted(cx, type.unqualified(), loc) &&
         std::all_of(r.bases.begin(), r.bases.end(),
                     [&](const BaseClass &b) { return isEqualityOfParts(cx, b.record->type, loc); }) &&
         std::all_of(r.fields.begin(), r.fields.end(),
                     [&](const Field *f) { return isEqualityOfParts(cx, f->type, loc); });
}

// The function with its type, or null for a template or an invalid one.
static Fn *typedFunction(Unit &u, Decl *d) {
  if (d->kind != DeclKind::Function)
    return nullptr;
  auto &f = as<Fn>(*d);
  return !f.tree || u.decls.typed(f) ? &f : nullptr;
}

bool Traits::isRelocatable(const Cx &cx, QualType type) {
  while (type->isArray())
    type = type.element();
  if (!type->isRecord())
    return type->isScalar() || type->isVector();
  auto &r = as<Class>(*type->record);
  for (const BaseClass &b : r.bases)
    if (b.is_virtual || !isRelocatable(cx, b.record->type))
      return false;
  for (const Field *f : r.fields)
    if (!f->type->isReference() && !isRelocatable(cx, f->type))
      return false;
  if (!r.destructor || r.destructor->is_deleted || !r.destructor->is_defaulted)
    return false;
  bool is_users = false;
  SmallVector<Decl *> members;
  u.lookup.constructorsOf(r, members);
  u.lookup.ownMembers(r, u.lookup.id_assign, members);
  for (Decl *d : members)
    if (const Fn *f = typedFunction(u, d);
        f && f->special != SpecialMember::None && f->special != SpecialMember::DefaultConstructor)
      is_users |= !f->is_implicit;
  if (r.is_union && !is_users && r.destructor->is_implicit)
    return true;
  for (const SpecialMember kind : {SpecialMember::MoveConstructor, SpecialMember::MoveAssignment}) {
    const Function *f = u.classes.selectSpecial(cx, r, kind, false);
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

// At most one class of a hierarchy with standard layout has fields.
static const Record &classWithFields(const Record &r) {
  for (const BaseClass &b : r.bases)
    if (const Record &x = classWithFields(*b.record); !x.fields.empty())
      return x;
  return r;
}

static bool isLayoutCompatible(QualType a, QualType b) {
  if (a->canonical == b->canonical)
    return true;
  if (a->isEnum() && b->isEnum())
    return a->enumeration->underlying->canonical == b->enumeration->underlying->canonical;
  if (!a->isRecord() || !b->isRecord())
    return false;
  if (!a->record->is_standard_layout || !b->record->is_standard_layout || a->record->is_union != b->record->is_union)
    return false;
  const Record &r = classWithFields(*a->record), &s = classWithFields(*b->record);
  auto is_same = [&](const Field *f, const Field *g) {
    return f->is_bit_field == g->is_bit_field && f->bit_width == g->bit_width && !f->is_no_unique_address &&
           !g->is_no_unique_address && isLayoutCompatible(f->type, g->type) &&
           (r.is_union || std::max(f->align, alignOf(f->type)) == std::max(g->align, alignOf(g->type)));
  };
  // Those of a union in any order.
  return r.is_union ? std::ranges::is_permutation(r.fields, s.fields, is_same)
                    : std::ranges::equal(r.fields, s.fields, is_same);
}

//===----------------------------------------------------------------------===//
// Traits
//===----------------------------------------------------------------------===//

NodeId Traits::check(const Cx &cx, uint16_t trait, std::span<const QualType> args, const ExprTree *index,
                     SourceLoc loc) {
  const TraitInfo &info = infos[trait];
  if (std::ranges::any_of(args, [](QualType t) { return !t; }))
    return Bad;
  if (info.count ? args.size() != info.count : args.empty())
    return cx.fail(loc, "wrong number of types for '" + std::string(info.name) + "'");
  if (index) {
    __int128 value = 0;
    const NodeId e = u.exprs.check(cx, *index);
    if (e == Bad)
      return Bad;
    if (!u.constants.constantInteger(cx, e, value))
      return cx.failed() ? Bad : cx.fail(loc, "expected a constant expression");
    QualType type = args[0];
    for (; value && type->isArray(); --value)
      type = type.element();
    return u.nodes.constant(cx, type->isArray() && !type->is_unbounded ? type->count : 0, u.types.sizeType(), loc);
  }
  const QualType a = args[0], b = args.size() > 1 ? args[1] : a;
  QualType element = a;
  while (element->isArray())
    element = element.element();
  const auto rest = args.subspan(1);
  bool is_trivial = false, is_noexcept = false, value = false;
  // Those that look into a class need its definition.
  auto need_record = [&]() -> const Record * {
    if (!element->isRecord())
      return nullptr;
    return u.nodes.requireComplete(cx, element, loc) && !cx.failed() ? element->record : nullptr;
  };
  // [meta.unary.prop]: an array of unknown bound may have elements of incomplete type.
  auto need_complete = [&] {
    return std::ranges::all_of(args, [&](QualType type) {
      if (type->isArray() && type->is_unbounded)
        return true;
      while (type->isArray())
        type = type.element();
      return !type->isRecord() || (u.nodes.requireComplete(cx, type, loc) && !cx.failed());
    });
  };
  auto has_only_trivial = [](const Record &r, SpecialMember kind) {
    return (r.trivial_members & bitOf(kind)) && !(r.nontrivial_members & bitOf(kind));
  };
  auto is_pod = [&](const Record &r) { return isTrivial(r) && r.is_standard_layout; };
  switch (info.id) {
  case Trait::Same:
    value = u.overloading.isSame(a, b);
    break;
  case Trait::BaseOf:
    value = a->isRecord() && b->isRecord() && !a->record->is_union && !b->record->is_union &&
            (a->canonical == b->canonical || (u.nodes.requireComplete(cx, b, loc) && u.overloading.isBaseOf(a, b)));
    break;
  case Trait::VirtualBaseOf:
    if (a->isRecord() && b->isRecord() && !a->record->is_union && !b->record->is_union &&
        u.nodes.requireComplete(cx, b, loc))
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
    return u.nodes.constant(cx, rank, u.types.sizeType(), loc);
  }
  case Trait::DataSize:
    if (!u.nodes.requireComplete(cx, a, loc))
      return Bad;
    return u.nodes.constant(cx, a->isRecord() ? a->record->data_size : sizeOf(a), u.types.sizeType(), loc);
  case Trait::StructuredBindingSize: {
    const QualType type = u.types.unqualified(a);
    const auto parts = u.stmts.partsOf(cx, type, loc);
    if (!parts || !u.stmts.mayBind(cx, type, *parts, loc))
      return Bad;
    return u.nodes.constant(cx, parts->count, u.types.sizeType(), loc);
  }
  case Trait::TypeOrder: {
    // Another file has to find the same order, so it is that of the names.
    const int order = mangleType(a).compare(mangleType(b));
    const QualType type = u.types.get(TypeKind::Int);
    return u.operators.threeWay(cx, u.nodes.constant(cx, order, type, loc), u.nodes.constant(cx, 0, type, loc), loc);
  }
  case Trait::LessFromSpaceship:
  case Trait::LessEqualFromSpaceship:
  case Trait::GreaterFromSpaceship:
  case Trait::GreaterEqualFromSpaceship: {
    Attempt trial(cx);
    const UnevaluatedOperand operand(u.operators, trial.cx);
    NodeId args[] = {valueOfType(operand.cx, a, loc), valueOfType(operand.cx, b, loc)};
    const Tok op = info.id == Trait::LessFromSpaceship        ? Tok::Less
                   : info.id == Trait::LessEqualFromSpaceship ? Tok::LessEqual
                   : info.id == Trait::GreaterFromSpaceship   ? Tok::Greater
                                                              : Tok::GreaterEqual;
    u.overloading.overloadedOperator(operand.cx, op, args, loc, false, true, &value);
    value &= !operand.cx.failed();
    break;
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
    value = u.classes.isTopConst(a);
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
    value = (a->isArray() ? isComplete(a) : u.nodes.tryComplete(a)) && !u.endsLater(a);
    break;
  case Trait::Empty:
    if (const Record *r = a->isRecord() && !a->record->is_union ? need_record() : nullptr)
      value = r->is_empty;
    break;
  case Trait::Polymorphic:
    if (const Record *r = a->isRecord() && !a->record->is_union ? need_record() : nullptr)
      value = r->is_polymorphic;
    break;
  case Trait::Abstract:
    if (const Record *r = a->isRecord() && !a->record->is_union ? need_record() : nullptr)
      value = r->is_abstract;
    break;
  case Trait::Final:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->is_final;
    break;
  case Trait::Aggregate:
    if (const Record *r = a->isRecord() ? need_record() : nullptr)
      value = r->is_aggregate;
    value |= a->isArray() || a->isVector();
    break;
  case Trait::StandardLayout:
    if (const Record *r = need_record())
      value = r->is_standard_layout;
    else
      value = !cx.failed() && (element->isScalar() || element->isVector()) && !element->isReference();
    break;
  case Trait::TriviallyCopyable:
    if (const Record *r = need_record())
      value = r->is_trivially_copyable;
    else
      value = !cx.failed() && (element->isScalar() || element->isVector()) && !element->isReference();
    break;
  case Trait::Trivial:
  case Trait::Pod:
    if (const Record *r = need_record())
      value = info.id == Trait::Pod
                  ? is_pod(*r)
                  : r->is_trivially_copyable && has_only_trivial(*r, SpecialMember::DefaultConstructor);
    else
      value = !cx.failed() && (element->isScalar() || element->isVector()) && !element->isReference();
    break;
  case Trait::LiteralType:
    if (const Record *r = need_record())
      value = r->is_literal;
    else
      value = !cx.failed();
    break;
  case Trait::UniqueRepresentation:
    need_record();
    value = !cx.failed() && !element->isVoid() && hasUniqueRepresentation(element);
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
    if (is_assign && u.classes.isTopConst(a))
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
      SmallVector<Decl *> members;
      if (is_constructor)
        u.lookup.constructorsOf(as<Class>(*element->record), members);
      else
        u.lookup.ownMembers(as<Class>(*element->record), u.lookup.id_assign, members);
      for (Decl *d : members)
        if (const Fn *f = typedFunction(u, d); f && f->special == kind) {
          value = true;
          throws |=
              !u.decls.isNoexcept(*f) || f->type->params.size() > size_t(kind != SpecialMember::DefaultConstructor);
        }
      value &= !throws;
    } else {
      value = !cx.failed() && (element->isScalar() || element->isVector()) && !(element->isReference() && !is_copy);
    }
    break;
  }
  case Trait::HasTrivialDestructor:
  case Trait::TriviallyDestructible:
    if (const Record *r = need_record())
      value = (r->trivial_members & bitOf(SpecialMember::Destructor)) &&
              (info.id == Trait::HasTrivialDestructor || isDestructible(a));
    else
      value = !cx.failed() && (a->isReference() || isDestructible(a));
    break;
  case Trait::TriviallyRelocatable:
  case Trait::CanPassInRegisters:
    if (const Record *r = need_record())
      value = r->is_passed_as_bytes && (info.id == Trait::TriviallyRelocatable || !a.quals());
    else if (info.id == Trait::CanPassInRegisters)
      cx.fail(loc, "'" + u.print(a) + "' is no class");
    else
      value = !cx.failed() && !element->isReference() && !element->isFunction() && isComplete(element);
    break;
  case Trait::CppTriviallyRelocatable:
    need_record();
    value = !cx.failed() && !a->is_variable && !element->isReference() && isRelocatable(cx, element);
    break;
  case Trait::BitwiseCloneable:
    need_record();
    value = !cx.failed() && isBitwiseCloneable(element);
    break;
  case Trait::TriviallyEqualityComparable:
    need_record();
    value = !cx.failed() && !a->isArray() && !a->isReference() && isComplete(a) && isEqualityOfParts(cx, a, loc) &&
            (a->isEnum() || hasUniqueRepresentation(a, /*needs_copy=*/false));
    break;
  case Trait::Destructible:
    value = need_complete() && isDestructible(a);
    break;
  case Trait::NothrowDestructible:
    value = need_complete() && isDestructible(a) &&
            (!element->isRecord() || u.decls.isNoexcept(*element->record->destructor));
    break;
  case Trait::Constructible:
    value = need_complete() && isConstructible(cx, a, rest, false, is_trivial, is_noexcept, loc);
    break;
  case Trait::NothrowConstructible:
    value = need_complete() && isConstructible(cx, a, rest, false, is_trivial, is_noexcept, loc) && is_noexcept;
    break;
  case Trait::TriviallyConstructible:
    value = need_complete() && isConstructible(cx, a, rest, false, is_trivial, is_noexcept, loc) && is_trivial;
    break;
  case Trait::Assignable:
    value = need_complete() && isAssignable(cx, a, b, is_trivial, is_noexcept, loc);
    break;
  case Trait::NothrowAssignable:
    value = need_complete() && isAssignable(cx, a, b, is_trivial, is_noexcept, loc) && is_noexcept;
    break;
  case Trait::TriviallyAssignable:
    value = need_complete() && isAssignable(cx, a, b, is_trivial, is_noexcept, loc) && is_trivial;
    break;
  case Trait::Convertible:
  case Trait::NothrowConvertible:
    if (a->isVoid() || b->isVoid())
      value = a->isVoid() && b->isVoid();
    else
      value = !b->isFunction() && !b->isArray() &&
              isConstructible(cx, b, {&a, 1}, true, is_trivial, is_noexcept, loc) &&
              (info.id == Trait::Convertible || is_noexcept);
    break;
  case Trait::ReferenceConvertsFromTemporary:
  case Trait::ReferenceConstructsFromTemporary:
  case Trait::ReferenceBindsToTemporary:
    if (!need_complete())
      return Bad;
    if (a->isReference() && !a.element()->isFunction() &&
        isConstructible(cx, a, {&b, 1}, info.id == Trait::ReferenceConvertsFromTemporary, is_trivial, is_noexcept,
                        loc)) {
      if (!bindsDirectly(cx, a, b, info.id != Trait::ReferenceConvertsFromTemporary, loc)) {
        value = true;
      } else if (info.id != Trait::ReferenceBindsToTemporary && !b->isReference()) {
        const QualType from = u.types.pointerTo(b);
        value = isConstructible(cx, u.types.pointerTo(a.element()), {&from, 1}, false, is_trivial, is_noexcept, loc);
      }
    }
    break;
  case Trait::LayoutCompatible:
    for (QualType x : {a, b})
      if (x->isRecord() && !u.nodes.requireComplete(cx, x, loc))
        return Bad;
    value = isLayoutCompatible(a, b);
    break;
  case Trait::InterconvertibleBaseOf:
    value = a->isRecord() && b->isRecord() && !a->record->is_union && !b->record->is_union &&
            (a->canonical == b->canonical ||
             (u.nodes.requireComplete(cx, b, loc) && b->record->is_standard_layout && u.overloading.isBaseOf(a, b)));
    break;
  case Trait::ImplicitLifetime:
    if (const Record *r = a->isRecord() ? need_record() : nullptr) {
      SmallVector<Decl *> constructors;
      u.init.constructorsOf(*r, constructors);
      value = (r->is_aggregate && r->destructor && (r->destructor->is_defaulted || r->destructor->is_deleted)) ||
              (r->has_trivial_destructor && std::ranges::any_of(constructors, [&](const Decl *d) {
                 const auto *f = d->kind == DeclKind::Function ? as<Function>(d) : nullptr;
                 return f && f->is_trivial && !f->is_deleted && u.deduction.satisfiesConstraints(*f);
               }));
    } else {
      value = !cx.failed() && !a->isReference() && !a->isFunction() && !a->isVoid();
    }
    break;
  }
  if (cx.failed())
    return Bad;
  return u.nodes.constant(cx, value, u.types.get(TypeKind::Bool), loc);
}
} // namespace lamvil::front
