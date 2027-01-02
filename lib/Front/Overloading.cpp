//===- Overloading.cpp - Implicit conversions and overload resolution --------===//
#include "Front/References.h"
#include <iterator>

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

const Overloads &Overloading::overloadsOf(const Cx &cx, NodeId e) { return u.overloads[uint32_t(cx.node(e).b)]; }

Function *Overloading::signatureOf(const Decl &d) {
  if (d.kind == DeclKind::Template) {
    Tmpl &t = u.templates.templateOf(d);
    return u.decls.typed(t) ? t.function : nullptr;
  }
  // A typedef with an error can have the name of a conversion function.
  if (!Fn::isKind(d.kind))
    return nullptr;
  Fn &f = as<Fn>(const_cast<Decl &>(d));
  return u.decls.typed(f) ? &f : nullptr;
}

bool Overloading::isSame(QualType a, QualType b) { return a->canonical == b->canonical && a.quals() == b.quals(); }
bool Overloading::isSameUnqualified(QualType a, QualType b) {
  return u.types.unqualified(a)->canonical == u.types.unqualified(b)->canonical;
}

bool Overloading::isSimilar(QualType a, QualType b, bool with_bounds) {
  if (a->canonical == b->canonical)
    return true;
  if (a->kind != b->kind)
    return false;
  switch (a->kind) {
  case TypeKind::Pointer:
    return isSimilar(a.element(), b.element(), with_bounds);
  case TypeKind::MemberPointer:
    return a->params[0]->canonical == b->params[0]->canonical && isSimilar(a.element(), b.element(), with_bounds);
  case TypeKind::Array:
    return (with_bounds ? a->is_unbounded == b->is_unbounded && a->count == b->count
                        : a->is_unbounded || b->is_unbounded || a->count == b->count) &&
           isSimilar(a.element(), b.element(), with_bounds);
  default:
    return false;
  }
}

static unsigned topQuals(QualType t) {
  while (t->isArray())
    t = t.element();
  return t.quals() & ~QualType::Restrict;
}

bool Overloading::addsQualifiers(QualType from, QualType to) {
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

bool Overloading::isBaseOf(QualType base, QualType derived) {
  if (!base->isRecord() || !derived->isRecord() || base->canonical == derived->canonical)
    return false;
  // The bases of a class are known from its opening brace on, before the class is complete.
  if (auto &c = as<Class>(*derived->record); !u.decls.complete(c))
    u.decls.completeBases(c);
  return isDerivedFrom(*derived->record, *base->record) && !u.endsLater(derived, /*has_bases=*/true);
}

//===----------------------------------------------------------------------===//
// Bases
//===----------------------------------------------------------------------===//

NodeId Overloading::toBase(const Cx &cx, NodeId object, const Record &base, SourceLoc loc) {
  if (object == Bad)
    return Bad;
  const Record &from = *cx.typeOf(object)->record;
  if (&from == &base)
    return object;
  SmallVector<uint32_t> path;
  const unsigned count = findBasePath(from, base, path);
  if (count != 1)
    return cx.fail(loc, count ? "ambiguous conversion from derived class '" + u.print(from.type) + "' to base class '" +
                                    u.print(base.type) + "'"
                              : "'" + u.print(base.type) + "' is no base of '" + u.print(from.type) + "'");
  return followPath(cx, object, path, loc);
}

NodeId Overloading::followPath(const Cx &cx, NodeId object, std::span<const uint32_t> path, SourceLoc loc) {
  for (uint32_t i : path) {
    const Record *next_record = cx.typeOf(object)->record->bases[i].record;
    NodeId r =
        u.nodes.add(cx, NodeKind::ToBase, next_record->type.with(cx.typeOf(object).quals()), loc, object, NodeId(i));
    cx.node(r).flags = cx.node(object).flags & (Node::LValue | Node::XValue);
    object = r;
  }
  return object;
}

NodeId Overloading::toPart(const Cx &cx, NodeId object, const Record &base, bool is_virtual, SourceLoc loc) {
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
  find(find, *cx.typeOf(object)->record);
  return followPath(cx, object, path, loc);
}

NodeId Overloading::toDerived(const Cx &cx, NodeId object, const Record &derived, SourceLoc loc) {
  if (object == Bad)
    return Bad;
  const Record &base = *cx.typeOf(object)->record;
  if (&derived == &base)
    return object;
  SmallVector<uint32_t> path;
  if (findBasePath(derived, base, path) != 1)
    return cx.fail(loc,
                   "ambiguous cast from base '" + u.print(base.type) + "' to derived '" + u.print(derived.type) + "'");
  std::vector<const Record *> records{&derived};
  for (uint32_t i : path) {
    if (records.back()->bases[i].is_virtual)
      return cx.fail(loc,
                     "cannot cast '" + u.print(base.type) + "' to '" + u.print(derived.type) + "' via virtual base");
    records.push_back(records.back()->bases[i].record);
  }
  for (size_t i = path.size(); i--;) {
    NodeId r = u.nodes.add(cx, NodeKind::ToDerived, records[i]->type.with(cx.typeOf(object).quals()), loc, object,
                           NodeId(path[i]));
    cx.node(r).flags = cx.node(object).flags & (Node::LValue | Node::XValue);
    object = r;
  }
  return object;
}

template <class F>
NodeId Overloading::adjustPointer(const Cx &cx, NodeId pointer, QualType type, SourceLoc loc, F convert) {
  if (pointer == Bad)
    return Bad;
  auto address_of = [&](NodeId value) {
    NodeId object = u.nodes.dereference(cx, value, loc);
    if (object != Bad)
      object = convert(object);
    return object == Bad ? Bad : u.nodes.cast(cx, u.init.addressOfObject(cx, object, loc), type);
  };
  // This is never null, and neither is the address of an object.
  const Node &n = cx.node(pointer);
  if (n.is(NodeKind::AddressOf) || (n.is(NodeKind::Load) && cx.node(n.a).is(NodeKind::DeclRef) && cx.function() &&
                                    cx.node(n.a).decl == cx.function()->this_param))
    return address_of(pointer);
  NodeId value = u.nodes.opaque(cx, cx.typeOf(pointer), loc);
  NodeId address = address_of(value);
  if (address == Bad)
    return Bad;
  if (u.nodes.isIntConst(cx, pointer) && !cx.node(pointer).int_value)
    return u.nodes.cast(cx, pointer, type);
  return u.nodes.add(cx, NodeKind::AdjustPointer, type.unqualified(), loc, pointer, NodeId::None, address, value);
}

NodeId Overloading::pointerToBase(const Cx &cx, NodeId pointer, QualType type, SourceLoc loc) {
  return adjustPointer(cx, pointer, type, loc,
                       [&](NodeId object) { return toBase(cx, object, *type.element()->record, loc); });
}

NodeId Overloading::pointerToDerived(const Cx &cx, NodeId pointer, QualType type, SourceLoc loc) {
  if (!u.decls.complete(as<Class>(*type.element()->record)) && cx.failed())
    return Bad;
  return adjustPointer(cx, pointer, type, loc,
                       [&](NodeId object) { return toDerived(cx, object, *type.element()->record, loc); });
}

//===----------------------------------------------------------------------===//
// Standard conversions
//===----------------------------------------------------------------------===//

// > 0 if `x` is more specialized than `y`, 0 if neither is. `num_args`: of a call.
int Overloading::compareTemplates(const Template &x, const Template &y, bool is_reversed, size_t num_args) {
  Tmpl &tx = u.templates.templateOf(x), &ty = u.templates.templateOf(y);
  return u.deduction.isMoreSpecialized(tx, ty, is_reversed, num_args) -
         u.deduction.isMoreSpecialized(ty, tx, is_reversed, num_args);
}

// Returns -1 if only the template arguments of `f` have a pack for one parameter of a template template parameter, 1 if
// only those of `g` have one, and 0 otherwise. The first `num_explicit` arguments do not count.
static int comparePackUse(const Function &f, const Function &g, size_t num_explicit = 0) {
  auto uses_pack = [&](const Function &x) {
    const Instance *i = x.instance;
    if (!i || !i->from)
      return false;
    const auto params = i->from->params;
    const size_t first = std::min({num_explicit, params.size(), i->args.size()});
    return Templates::usesPackForOne(params.subspan(first), i->args.subspan(first));
  };
  return int(uses_pack(g)) - int(uses_pack(f));
}

// Compares the constraints of two functions whose address is taken, which only tell apart what has the same parameters.
int Overloading::compareAddressConstraints(const Function &f, const Function &g) {
  auto signature_of = [](const Function &x) -> const Function & {
    return x.instance && x.instance->from ? *x.instance->from->function : x;
  };
  const Function &x = signature_of(f), &y = signature_of(g);
  // [temp.func.order]: constraints only count if each template takes the function type of the other.
  if (f.instance && g.instance && !isSame(x.type.element(), y.type.element()))
    return 0;
  if (f.type->method_quals != g.type->method_quals || f.type->ref_qualifier != g.type->ref_qualifier)
    return 0;
  const std::vector<QualType> p = u.deduction.comparedParams(x, y, ~size_t(0), true),
                              q = u.deduction.comparedParams(y, x, ~size_t(0), true);
  return std::ranges::equal(p, q, [&](QualType s, QualType t) { return isSame(s, t); })
             ? u.deduction.compareConstraints(f, g)
             : 0;
}

// Like compareTemplates() for instances of templates whose address is taken.
int Overloading::compareInstances(const Function &f, const Function &g, size_t num_explicit) {
  const Template &x = *f.instance->from, &y = *g.instance->from;
  if (const int c = comparePackUse(f, g, num_explicit))
    return c;
  if (const int c = compareTemplates(x, y))
    return c;
  return compareAddressConstraints(f, g);
}

// The conditions of the attributes enable_if, which are all in one declaration.
static SmallVector<ExprTree *> enableIf(const FunctionTree *t, const FunctionTree **of = nullptr) {
  SmallVector<ExprTree *> conditions;
  for (; t && conditions.empty(); t = t->next_declaration())
    for (const AttributeTrees list : {t->attributes(), t->specifiers ? t->specifiers->attributes : AttributeTrees(),
                                      t->type ? t->type->attributes() : AttributeTrees()})
      for (const AttributeTree &a : list)
        if (a.name && !a.args.empty() && (a.name->name == "enable_if" || a.name->name == "__enable_if__")) {
          if (of)
            *of = t;
          conditions.push_back(a.args[0]);
        }
  return conditions;
}

// > 0 if `f` has more of them, which is better.
static int compareEnableIf(const Function &f, const Function &g) {
  return int(enableIf(as<Fn>(f).tree).size()) - int(enableIf(as<Fn>(g).tree).size());
}

Function *Overloading::functionOfType(const Cx &cx, NodeId e, QualType type, bool is_any_class) {
  // &f is a pointer: no reference binds to it.
  if ((type->isReference() || type->isFunction()) && cx.node(e).extra & AddressTaken)
    return nullptr;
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
  const Overloads &o = overloadsOf(cx, e);
  SmallVector<Decl *> found;
  collectOverloads(o.decls, found);
  const QualType wanted = u.types.withoutNoexcept(type);
  const bool is_noexcept = type.isNoexcept() && u.types.has_noexcept_types;
  Function *match = nullptr;
  auto compare = [&](const Function &f, const Function &g) {
    if (const int c = compareEnableIf(f, g))
      return c;
    return f.instance ? compareInstances(f, g, o.args.size()) : u.deduction.compareConstraints(f, g);
  };
  for (Decl *d : found)
    if (d->kind == DeclKind::Function && o.args.empty()) {
      Function *f = signatureOf(*d);
      if (!f || as<Fn>(f)->numSizes() || !fits(*f) || !u.decls.result(as<Fn>(*f), cx, cx.locOf(e)))
        continue;
      if (u.types.withoutNoexcept(f->type)->canonical == wanted->canonical &&
          (!is_noexcept || u.decls.isNoexcept(*f)) && u.deduction.satisfiesConstraints(*f) &&
          isEnabled(cx, *f, {}, /*is_call=*/false) && (!match || compare(*f, *match) > 0))
        match = f;
    }
  // A template is only better if it has more conditions.
  if (match && std::ranges::none_of(found, [&](const Decl *d) {
        return d->kind == DeclKind::Template &&
               !enableIf(as<FunctionTree>(u.templates.templateOf(*d).tree->pattern)).empty();
      }))
    return match;
  SmallVector<Function *> instances;
  for (Decl *d : found)
    if (d->kind == DeclKind::Template)
      if (Function *f = u.deduction.fromType(cx, u.templates.templateOf(*d), o.args, wanted);
          f && fits(*f) && isEnabled(cx, *f, {}, /*is_call=*/false) && (!is_noexcept || u.decls.isNoexcept(*f)))
        instances.push_back(f);
  if (instances.empty())
    return match;
  Function *best = instances[0];
  for (Function *f : instances)
    if (f != best && compare(*f, *best) > 0)
      best = f;
  return match && compareEnableIf(*best, *match) <= 0 ? match : best;
}

bool Overloading::checkAddress(const Cx &cx, const Function &f, NodeId e, QualType type, SourceLoc loc) {
  if (u.references)
    u.references->choose(cx, cx.locOf(e), f);
  return !isAmbiguousAddress(cx, f, e, type) ||
         cx.failTo(loc, "address of overloaded function '" + u.operators.nameOf(f) + "' is ambiguous");
}

// Whether another function that `e` names fits `type` as well as `f`, which functionOfType() found.
bool Overloading::isAmbiguousAddress(const Cx &cx, const Function &f, NodeId e, QualType type) {
  const bool is_from_template = f.instance && f.instance->from;
  const bool is_member = !is_from_template && f.parent;
  if (is_member ? !f.has_requires_clause : !is_from_template && f.instance)
    return false;
  const Overloads &o = overloadsOf(cx, e);
  SmallVector<Decl *> found;
  collectOverloads(o.decls, found);
  const bool is_noexcept = u.types.has_noexcept_types && (type->isFunction() ? type : type.element()).isNoexcept();
  auto is_worse = [&](Function &g) {
    return compareEnableIf(f, g) > 0 || (is_noexcept && !u.decls.isNoexcept(g)) ||
           !isEnabled(cx, g, {}, /*is_call=*/false);
  };
  // clang does not compare the operator of a lambda with other templates if its object is explicit.
  auto is_of_lambda = [](const Function &g) { return g.parent && g.parent->is_lambda && g.hasExplicitObject(); };
  if (is_from_template) {
    return std::ranges::any_of(found, [&](Decl *d) {
      if (d == f.instance->from || d->kind != DeclKind::Template)
        return false;
      Tmpl &other = u.templates.templateOf(*d);
      Fn *g = u.deduction.fromType(cx, other, o.args, u.types.withoutNoexcept(f.type));
      return g && g->is_static_member == f.is_static_member && !is_of_lambda(f) && !is_of_lambda(*g) && !is_worse(*g) &&
             compareInstances(f, *g, o.args.size()) <= 0;
    });
  }
  // Member functions of a class with the same type only differ in their requires-clauses.
  if (is_member)
    return std::ranges::any_of(found, [&](Decl *d) {
      if (d == &f || d->kind != DeclKind::Function || !signatureOf(*d))
        return false;
      auto &g = as<Function>(*d);
      return g.parent == f.parent && g.is_static_member == f.is_static_member &&
             isSame(u.types.withoutNoexcept(g.type), u.types.withoutNoexcept(f.type)) &&
             u.deduction.satisfiesConstraints(g) && !is_worse(g) && u.deduction.compareConstraints(f, g) <= 0;
    });
  for (const Decl *d : found)
    if (d != &f && d->kind == DeclKind::Function && signatureOf(*d) &&
        isSame(u.types.withoutNoexcept(d->type), u.types.withoutNoexcept(f.type)))
      if (const auto &g = as<Function>(*d); !g.instance && !Classes::isConstrained(g) && !Classes::isConstrained(f) &&
                                            !(g.is_extern_c && f.is_extern_c) && !is_worse(const_cast<Function &>(g)))
        return true;
  return false;
}

Function *Overloading::onlyFunction(const Cx &cx, NodeId e) {
  const Overloads &o = overloadsOf(cx, e);
  SmallVector<Decl *> found;
  collectOverloads(o.decls, found);
  SmallVector<Function *> candidates;
  for (Decl *d : found) {
    Function *f = nullptr;
    // Without arguments a template can be any function.
    if (d->kind == DeclKind::Template && !o.has_args)
      return nullptr;
    if (d->kind == DeclKind::Function && !o.has_args)
      f = signatureOf(*d);
    else if (d->kind == DeclKind::Template)
      f = u.deduction.specialize(cx, u.templates.templateOf(*d), o.args);
    // Only a call can pass the sizes.
    if (f && !as<Fn>(f)->numSizes() && std::ranges::find(candidates, f) == candidates.end() &&
        u.deduction.satisfiesConstraints(*f) && isEnabled(cx, *f, {}, /*is_call=*/false))
      candidates.push_back(f);
  }
  const auto only = std::ranges::find_if(candidates, [&](const Function *f) {
    return std::ranges::all_of(candidates,
                               [&](const Function *g) { return f == g || compareAddressConstraints(*f, *g) > 0; });
  });
  return only == candidates.end() ? nullptr : *only;
}

QualType Overloading::shownType(const Cx &cx, NodeId e) {
  const QualType type = cx.typeOf(e);
  const Function *const f = type->kind == TypeKind::Overload && !cx.errors->isQuiet() ? onlyFunction(cx, e) : nullptr;
  if (!f || !(cx.node(e).extra & AddressTaken))
    return f ? f->type : type;
  return f->parent && !f->is_static_member ? u.types.memberPointerTo(f->type, f->parent->type)
                                           : u.types.pointerTo(f->type);
}

StandardConversion Overloading::standardConversion(const Cx &cx, NodeId e, QualType to) {
  const Node n = cx.node(e);
  QualType from = n.type;
  StandardConversion c;
  c.to = to = to.unqualified();
  auto exact = [&] {
    c.rank = StandardConversion::Exact;
    c.from = from;
    return c;
  };
  if (from->kind == TypeKind::Overload) {
    const Function *f = to->isBool() ? onlyFunction(cx, e) : functionOfType(cx, e, to);
    if (!f || (!to->isBool() && isAmbiguousAddress(cx, *f, e, to)))
      return c;
    const QualType type = u.decls.typeOf(*f);
    from = f->parent && !f->is_static_member ? u.types.memberPointerTo(type, f->parent->type) : u.types.pointerTo(type);
  }
  if (from->kind == TypeKind::BracedList || from->kind == TypeKind::Dependent)
    return c;
  if (from->isArray())
    from = u.types.pointerTo(u.types.qualified(from.element(), from.quals()));
  else if (from->isFunction())
    from = u.types.pointerTo(from);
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
    // enum E : bool
    if (from->isEnum() && from->enumeration->is_fixed && from->enumeration->underlying->isBool()) {
      c.rank = StandardConversion::Promotion, c.is_to_underlying = true;
      return c;
    }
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
      const QualType promoted = u.nodes.promotedType(cx, e);
      const bool is_promotable = from->isEnum() || from->kind < TypeKind::Int || promoted->canonical != from->canonical;
      if (is_promotable &&
          (promoted->canonical == to->canonical || (from->isEnum() && from->enumeration->is_fixed &&
                                                    from->enumeration->underlying->canonical == to->canonical))) {
        c.rank = StandardConversion::Promotion;
        c.is_to_underlying = from->isEnum() && promoted->canonical != to->canonical;
        return c;
      }
    } else if ((from->kind == TypeKind::Float && to->kind == TypeKind::Double) ||
               (from->kind == TypeKind::Half && to->kind == TypeKind::Float)) {
      c.rank = StandardConversion::Promotion;
      return c;
    }
    if (from->isComplex() != to->isComplex()) {
      c.rank = StandardConversion::ComplexToReal;
      return c;
    }
    if (from->isComplex()) {
      const QualType a = from.element(), b = to.element();
      if ((a->kind == TypeKind::Float && b->kind == TypeKind::Double) ||
          (a->isInteger() && a->kind < TypeKind::Int && b->kind == TypeKind::Int)) {
        c.rank = StandardConversion::Promotion;
        return c;
      }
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
    return u.nodes.isNullConstant(cx, e) ? conversion() : c;
  if (to->isPointer()) {
    if (from->kind == TypeKind::NullPtr || (from->isInteger() && u.nodes.isNullConstant(cx, e)))
      return conversion();
    if (!from->isPointer())
      return c;
    const QualType a = from.element(), b = to.element();
    if (isSimilar(a, b)) {
      // An extension, see compareCandidates(): a string literal can still become a "char *", as in C++98.
      c.is_deprecated = n.is(NodeKind::String) && !topQuals(b) &&
                        (b->kind == TypeKind::Char || b->kind == TypeKind::WChar) &&
                        !cx.body().strings[uint32_t(n.a)].is_utf8;
      return c.is_deprecated || addsQualifiers(a, b) ? exact() : c;
    }
    if (a->isFunction() && b->isFunction())
      return u.types.withoutNoexcept(a)->canonical == b->canonical ? exact() : c;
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
    if (from->kind == TypeKind::NullPtr || (from->isInteger() && u.nodes.isNullConstant(cx, e)))
      return conversion();
    if (!from->isMemberPointer())
      return c;
    QualType a = from.element(), b = to.element();
    if (a->isFunction() && b->isFunction()
            ? u.types.withoutNoexcept(a)->canonical != b->canonical && a->canonical != b->canonical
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

bool Overloading::isReferenceRelated(QualType to, QualType from) {
  return isSimilar(to, from) || isBaseOf(to, from) ||
         (to->isFunction() && from->isFunction() && u.types.withoutNoexcept(from)->canonical == to->canonical);
}

bool Overloading::isReferenceCompatible(QualType to, QualType from) {
  if (to->canonical != from->canonical && isSimilar(to, from))
    return addsQualifiers(from, to);
  return isReferenceRelated(to, from) && !(topQuals(from) & ~topQuals(to)) &&
         (!(from.quals() & QualType::Restrict) || to.quals() & QualType::Restrict);
}

// Returns whether the implicit object parameters have the same type: `C &` without a ref-qualifier and with "&".
static bool hasSameObject(const Function &a, const Function &b) {
  return a.type->method_quals == b.type->method_quals && (a.type->ref_qualifier == 2) == (b.type->ref_qualifier == 2);
}

// [basic.scope.scope]: whether they cannot be overloaded for their objects. One without a ref-qualifier takes both
// kinds. `b` can be a member of a base class that a using-declaration in the class of `a` names.
static bool haveCorrespondingObjects(const Function &a, const Function &b) {
  if (!a.hasExplicitObject() && !b.hasExplicitObject())
    return a.type->method_quals == b.type->method_quals &&
           (a.type->ref_qualifier == b.type->ref_qualifier || !a.type->ref_qualifier || !b.type->ref_qualifier);
  auto takes_both = [](const Function &f) { return !f.hasExplicitObject() && !f.type->ref_qualifier; };
  // `type` is null for the class of `a`, which implicit objects of `b` have, too.
  struct Object {
    TypeKind reference;
    const Type *type;
    unsigned quals;
  };
  auto object_of = [&](const Function &f) -> Object {
    if (!f.hasExplicitObject())
      return {f.type->ref_qualifier == 2 ? TypeKind::RValueReference : TypeKind::LValueReference, nullptr,
              unsigned(f.type->method_quals)};
    const QualType t = f.type->params[0], value = t->isReference() ? t.element() : t;
    return {t->isReference() ? t->kind : TypeKind::Void,
            value->isRecord() && value->record == a.parent ? nullptr : value->canonical, value.quals()};
  };
  const Object x = object_of(a), y = object_of(b);
  return x.type == y.type && x.quals == y.quals && (takes_both(a) != takes_both(b) || x.reference == y.reference);
}

void Overloading::collectConversions(const Cx &cx, const Record &r, SmallVector<Decl *> &found) {
  if (!r.has_conversions)
    return;
  // With the class that says it, also in a using-declaration.
  struct Entry {
    Decl *function;
    const Function *signature;
    const Record *owner;
  };
  SmallVector<Entry> all;
  // A class that ends behind a late body is incomplete there: "requires { f(x); }" must not use its conversions.
  if (cx.errors->isQuiet() && u.endsLater(r.type))
    return;
  const Identifier *const name = u.lookup.id_conversion;
  auto visit = [&](auto &self, const Record &c) -> void {
    SmallVector<Decl *> own;
    u.lookup.ownMembers(as<Class>(const_cast<Record &>(c)), name, own);
    for (Decl *d : own) {
      Decl *f = targetOf(d);
      if (std::ranges::any_of(all, [&](const Entry &e) { return e.function == f && e.owner == &c; }))
        continue;
      if (const Function *signature = signatureOf(*f))
        all.push_back({f, signature, &c});
    }
    for (const BaseClass &b : c.bases)
      self(self, *b.record);
  };
  visit(visit, r);
  auto is_same_clause = [&](const Function &f, const Function &g) {
    return u.decls.isSameClause(const_cast<Fn &>(as<Fn>(f)), const_cast<Fn &>(as<Fn>(g)));
  };
  for (const auto &[f, signature, owner] : all) {
    // One of a derived class with the same type hides it. In the class itself, one of its own hides what a
    // using-declaration names if the qualifiers of the object agree, too.
    const bool is_own = signature->parent == owner;
    const bool is_hidden = std::ranges::any_of(all, [&](const Entry &o) {
      return (o.owner != owner || (o.signature->parent == o.owner && !is_own)) && o.function->kind == f->kind &&
             isSame(o.signature->type.element(), signature->type.element()) &&
             (o.owner == owner
                  ? haveCorrespondingObjects(*o.signature, *signature) && is_same_clause(*o.signature, *signature)
                  : isDerivedFrom(*o.owner, *owner));
    });
    if (!is_hidden && !cx.failed() && std::ranges::find(found, f) == found.end())
      found.push_back(f);
  }
}

bool Overloading::isHiddenConversion(Decl &d, std::span<Decl *const> members) {
  if (d.kind != DeclKind::Using)
    return false;
  Decl *const target = targetOf(&d);
  const Function *const f = signatureOf(*target);
  return f && std::ranges::any_of(members, [&](Decl *o) {
           const Function *const g = o->kind == target->kind ? signatureOf(*o) : nullptr;
           return g && isSame(g->type.element(), f->type.element()) && haveCorrespondingObjects(*g, *f);
         });
}

void Overloading::findConversion(const Cx &cx, const Record &r, QualType to, SmallVector<Decl *> &found, bool deduces) {
  // The functions of a class. `virtual_base`: the last virtual base on the path to it, or null.
  struct Members {
    const Record *owner, *virtual_base;
    SmallVector<Decl *> decls;
  };
  SmallVector<Members> all;
  auto members_of = [&](const Record &c, bool with_templates) {
    SmallVector<Decl *> own, decls;
    u.lookup.ownMembers(as<Class>(const_cast<Record &>(c)), u.lookup.id_conversion, own);
    auto add = [&](Decl *d) {
      // Null if its type has an error.
      const Function *const f = d ? signatureOf(*d) : nullptr;
      if (f && isSame(f->type.element(), to) && (!f->instance || u.deduction.satisfiesConstraints(*f)))
        decls.push_back(d);
    };
    for (Decl *d : own) {
      if (isHiddenConversion(*d, own))
        continue;
      Decl *const target = targetOf(d);
      if (target->kind == DeclKind::Template) {
        if (with_templates && !deduces) {
          decls.push_back(d);
        } else if (with_templates) {
          Tmpl &t = u.templates.templateOf(*target);
          Fn *const f = u.deduction.conversion(cx, t, NodeId::None, to);
          // operator int(this const auto &): the call deduces the type of the object.
          add(f || !t.function || !t.function->hasExplicitObject() ? f : target);
        }
      } else if (target->kind == DeclKind::Function) {
        add(target);
      }
    }
    return decls;
  };
  auto visit = [&](auto &self, const Record &c, const Record *virtual_base, bool with_templates) -> void {
    if (auto decls = members_of(c, with_templates || &c == &r); !decls.empty())
      all.push_back({&c, virtual_base, std::move(decls)});
    else
      for (const BaseClass &b : c.bases)
        self(self, *b.record, b.is_virtual ? b.record : virtual_base, with_templates);
  };
  visit(visit, r, nullptr, false);
  if (all.empty())
    visit(visit, r, nullptr, true);
  for (const Members &m : all) {
    // struct A { operator int(); }; struct B : virtual A { operator int(); }; struct C : virtual A, B {};
    const bool is_hidden = m.virtual_base && std::ranges::any_of(all, [&](const Members &o) {
                             return o.owner != m.owner && Lookup::hasVirtualBase(*o.owner, *m.virtual_base);
                           });
    for (Decl *d : m.decls)
      if (!is_hidden && std::ranges::find(found, d) == found.end())
        found.push_back(d);
  }
}

Conversion Overloading::userConversion(const Cx &cx, NodeId e, QualType to, bool with_explicit, bool only_values,
                                       bool is_ranking) {
  Conversion result;
  const Node n = cx.node(e);
  SmallVector<Candidate> candidates;
  const QualType target = to->isReference() ? to.element() : to;
  auto add_constructors = [&](bool is_direct) {
    if (!target->isRecord() || !u.decls.complete(as<Class>(*target->record)))
      return;
    SmallVector<NodeId> args;
    if (n.is(NodeKind::BracedList))
      args.assign(cx.body().list(n).begin(), cx.body().list(n).end());
    else
      args.push_back(e);
    SmallVector<Decl *> constructors;
    u.init.constructorsOf(*target->record, constructors);
    // The copy of a value that was made by another conversion takes no further one.
    Cx nested = cx;
    nested.is_nested_conversion = true;
    const size_t first = candidates.size();
    addCandidates(nested, constructors, NodeId::None, args, {}, is_direct, candidates);
    for (size_t i = first; i != candidates.size(); ++i)
      candidates[i].is_direct = is_direct;
  };
  if (!to->isReference())
    add_constructors(with_explicit);
  // Whether an rvalue reference to a number or pointer is initialized, also one that stands for a const lvalue
  // reference. By [dcl.init.ref]/5.4 it binds to a temporary if no function gives an rvalue that it can bind to.
  // Functions that return lvalues compete for the temporary, too.
  const bool is_rvalue = to->kind == TypeKind::RValueReference && target->isScalar();
  // Whether a function gives an lvalue of the type or a const object, which an rvalue reference does not bind to.
  bool is_left_out = false;
  if (n.type->isRecord() && u.decls.complete(as<Class>(*n.type->record))) {
    SmallVector<Decl *> functions;
    collectConversions(cx, *n.type->record, functions);
    if (n.type->record->is_lambda && n.type->record->call_template && n.type->record->has_conversions)
      if (Function *f = u.lambdas.conversionOf(cx, as<Class>(*n.type->record), target))
        functions.push_back(f);
    for (Decl *d : functions) {
      Function *f;
      // An explicit one is no candidate, so nothing in it may be an error.
      if (d->kind == DeclKind::Template && as<Template>(d)->function->is_explicit && !with_explicit)
        continue;
      if (d->kind == DeclKind::Template)
        f = u.deduction.conversion(cx, u.templates.templateOf(*d), e, to);
      else
        f = as<Function>(d);
      if (!f || cx.failed() || (f->is_explicit && !with_explicit) || !u.decls.typed(as<Fn>(*f)))
        continue;
      // Constraints can ask for what is deduced just now: only those of functions with a fitting type count.
      const bool is_deduced = u.init.containsAuto(f->type.element());
      if ((is_deduced && !u.deduction.satisfiesConstraints(*f)) || !u.decls.result(as<Fn>(*f), cx, n.loc))
        continue;
      const QualType type = f->type.element();
      if (only_values && !isSame(type.unqualified(), to.unqualified()))
        continue;
      const QualType value = type->isReference() ? type.element() : type;
      // [over.match.conv]: the type of an explicit function becomes `target` by at most a qualification conversion.
      if (f->is_explicit &&
          !(isSimilar(value, target) && addsQualifiers(value.unqualified(), target.with(QualType::Const))))
        continue;
      Candidate c{.function = f};
      const bool is_bound =
          to->isReference() && isReferenceCompatible(target, value) && !(is_rvalue && type->isLValueReference());
      if (to->isReference()) {
        const bool gives_lvalue = type->isLValueReference() || value->isFunction();
        if (to->isLValueReference() ? !gives_lvalue : gives_lvalue && !value->isFunction() && !is_rvalue) {
          is_left_out |= isReferenceRelated(target, value);
          continue;
        }
        if (!is_bound && !is_rvalue) {
          is_left_out |= target->isRecord() && isReferenceRelated(target, value);
          continue;
        }
      }
      if (is_bound) {
        c.result = {.rank = isSimilar(target, value) ? StandardConversion::Exact : StandardConversion::Conversion,
                    .is_reference = true,
                    .is_rvalue_reference = !to->isLValueReference(),
                    .binds_rvalue = !type->isLValueReference() && !value->isFunction(),
                    .binds_function = value->isFunction(),
                    .from = value,
                    .to = target};
        c.result.is_derived_to_base = !isSimilar(target, value);
      } else {
        NodeId v = u.nodes.opaque(cx, value, n.loc);
        if (type->isReference() || value->isArray() || value->isFunction())
          cx.node(v).flags |= Node::LValue, cx.node(v).type = value;
        c.result = standardConversion(cx, v, to->isReference() ? u.types.unqualified(target) : to);
        if (!c.result)
          continue;
      }
      Conversion object = objectConversion(cx, e, *f);
      if (!object || (!is_deduced && !u.deduction.satisfiesConstraints(*f)))
        continue;
      c.conversions.push_back(object);
      candidates.push_back(std::move(c));
    }
  }
  // [over.match.ref]: if the reference can bind to what a function gives, only such functions are candidates.
  auto binds = [](const Candidate &c) { return c.result.is_reference; };
  if (is_rvalue && std::ranges::any_of(candidates, binds))
    erase_if(candidates, [&](const Candidate &c) { return !binds(c); });
  if (candidates.empty() && !is_left_out)
    return result;
  // They also compete with functions for the temporary that a reference binds to.
  if (to->kind == TypeKind::RValueReference && !is_ranking)
    add_constructors(/*is_direct=*/false);
  if (candidates.empty())
    return result;
  bool is_ambiguous = false;
  const Candidate *best = bestCandidate(candidates, is_ambiguous);
  // [dcl.init.ref]/5.4: an rvalue reference does not bind to a copy of an lvalue of its type.
  if (best && is_rvalue)
    if (const QualType type = best->function->type.element();
        type->isReference() && !best->result.is_reference && isReferenceRelated(target, type.element()))
      return result;
  result.kind = Conversion::User;
  result.is_ambiguous = !best;
  if (best) {
    result.function = best->function;
    result.standard = best->result;
    if (!result.standard)
      result.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
    result.standard.is_deprecated = best->conversions.size() == 1 && best->conversions[0].standard.is_deprecated;
  }
  return result;
}

Conversion Overloading::objectConversion(const Cx &cx, NodeId object, const Function &f) {
  Conversion c;
  if (f.function_kind == FunctionKind::Conversion && f.hasExplicitObject()) {
    // Not by the same function.
    Cx nested = cx;
    nested.is_nested_conversion = true;
    return conversionTo(nested, object, f.type->params[0]);
  }
  if (f.is_static_member || !f.parent || f.function_kind == FunctionKind::Constructor) {
    c.kind = Conversion::Standard;
    c.standard = {.rank = StandardConversion::Exact};
    c.standard.is_plain_object = true;
    return c;
  }
  const Node &n = cx.node(object);
  // x.B::f() with more than one B::A in x: x is B already, but a function with an explicit object parameter takes x.
  const QualType from = cx.typeOf(writtenObject(cx, object));
  QualType to = Classes::objectOf(f);
  if (!from->isRecord() || (from.quals() & ~to.quals() & ~unsigned(QualType::Restrict)))
    return c;
  bool is_same = from->record == f.parent;
  if (!is_same && !isDerivedFrom(*from->record, *f.parent))
    return c;
  // [over.match.funcs]/4: a conversion function counts as a member of the class of the object.
  if (f.function_kind == FunctionKind::Conversion)
    is_same = true, to = u.types.qualified(from.unqualified(), to.quals());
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

bool Overloading::isStringForArray(const Cx &cx, QualType type, NodeId e) {
  const Node n = cx.node(e);
  if (!type->isArray() || !n.is(NodeKind::String) || !type.element()->isInteger())
    return false;
  const QualType a = u.types.unqualified(type.element()), b = u.types.unqualified(n.type.element());
  return a->canonical == b->canonical ||
         (b->kind == TypeKind::Char && sizeOf(a) == 1 && a->isBuiltinInteger() && !a->isBool() &&
          a->kind != TypeKind::Char8) ||
         (b->kind == TypeKind::Char8 && (a->kind == TypeKind::Char || a->kind == TypeKind::UChar));
}

Conversion Overloading::listConversion(const Cx &cx, NodeId list, QualType to) {
  Conversion c;
  const SmallVector<NodeId> items = u.init.listOf(cx, list);
  if (to->isReference()) {
    const QualType target = to.element();
    if (to->isLValueReference() && topQuals(target) != QualType::Const) {
      // {x} binds as x does if it is an object of the type, or a function.
      if (items.size() != 1 || cx.node(items[0]).is(NodeKind::BracedList))
        return c;
      const QualType from = cx.typeOf(items[0]);
      return from->kind == TypeKind::Overload || isReferenceRelated(target, from) ? conversionTo(cx, items[0], to) : c;
    }
    if (items.size() == 1 && !cx.node(items[0]).is(NodeKind::BracedList) &&
        !cx.node(items[0]).is(NodeKind::Designator) && cx.typeOf(items[0])->kind != TypeKind::Overload &&
        isReferenceRelated(target, cx.typeOf(items[0])))
      return conversionTo(cx, items[0], to);
    c = listConversion(cx, list, u.types.unqualified(target));
    if (c)
      c.standard.is_reference = true, c.standard.is_rvalue_reference = !to->isLValueReference(),
      c.standard.binds_rvalue = true, c.standard.to = target;
    // [over.ics.rank]/3.1 compares arrays of the same element type: not int with const int.
    if (c.array)
      c.array = target;
    return c;
  }
  if (!to->isArray() && !(to->isRecord() && u.decls.complete(as<Class>(*to->record)) && to->record->is_aggregate) &&
      std::ranges::any_of(items, [&](NodeId i) { return cx.node(i).is(NodeKind::Designator); }))
    return c;
  auto standard = [&](StandardConversion::Rank rank) {
    c.kind = Conversion::Standard;
    c.standard = {.rank = rank, .from = to, .to = to};
    return c;
  };
  auto worst_of = [&](QualType element) {
    Conversion worst = standard(StandardConversion::Exact);
    for (NodeId item : items) {
      Conversion i = conversionTo(cx, item, element);
      if (!i)
        return i;
      i.is_initializer_list = false;
      if (compareConversions(worst, i) > 0)
        worst = i;
    }
    return worst;
  };
  if (QualType element = u.init.initializerListElement(to)) {
    c = worst_of(element);
    c.is_initializer_list = bool(c);
    return c;
  }
  if (to->isArray()) {
    if (items.size() == 1 && isStringForArray(cx, to, items[0]))
      return standard(StandardConversion::Exact);
    // An array has at least one element.
    if (to->is_unbounded ? items.empty() : items.size() > to->count)
      return c;
    c = worst_of(to.element());
    // [over.ics.list]/6: {} makes the elements that are not in the list.
    if (c && !to->is_unbounded && items.size() < to->count && !to.element()->isScalar()) {
      const Conversion rest = conversionTo(cx, u.init.bracedList(cx, {}, cx.node(list).loc), to.element());
      if (!rest || compareConversions(c, rest) > 0)
        c = rest;
      if (!c)
        return c;
    }
    c.array = to, c.num_elements = to->is_unbounded ? items.size() : to->count;
    return c;
  }
  if (to->isRecord()) {
    if (!u.decls.complete(as<Class>(*to->record)))
      return c;
    if (items.size() == 1 && !cx.node(items[0]).is(NodeKind::BracedList) &&
        !cx.node(items[0]).is(NodeKind::Designator) && cx.typeOf(items[0])->isRecord() &&
        (cx.typeOf(items[0])->record == to->record || isBaseOf(to, cx.typeOf(items[0])))) {
      // One of the constructors has to take it. That for a list is a conversion by the user.
      bool is_ambiguous = false, takes_list = false;
      if (!to->record->is_aggregate)
        c.function = u.init.listConstructor(cx, *to->record, list, /*with_explicit=*/false, is_ambiguous, &takes_list);
      if (!takes_list)
        return to->record->is_aggregate || c.function || is_ambiguous ? conversionTo(cx, items[0], to) : c;
      c.kind = Conversion::User, c.is_ambiguous = is_ambiguous;
      c.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
      return c;
    }
    if (to->record->is_aggregate) {
      if (!u.init.canInitializeAggregate(cx, to, items))
        return c;
      c.kind = Conversion::User;
      c.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
      return c;
    }
    if (const Function *f = items.empty()
                                ? u.classes.selectSpecial(cx, *to->record, SpecialMember::DefaultConstructor, false)
                                : nullptr;
        f && f->is_explicit)
      return c;
    if (items.empty() && to->record->has_trivial_default_constructor) {
      c.kind = Conversion::User;
      c.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
      return c;
    }
    bool is_ambiguous = false;
    Function *f = u.init.listConstructor(cx, *to->record, list, /*with_explicit=*/false, is_ambiguous);
    if (!f && !is_ambiguous)
      return c;
    c.kind = Conversion::User;
    c.function = f;
    c.is_ambiguous = is_ambiguous;
    c.standard = {.rank = StandardConversion::Exact, .from = to, .to = to};
    return c;
  }
  if (items.empty()) {
    c = standard(StandardConversion::Exact);
    // {} is no pointer whose qualifiers could change.
    if (to->isPointer() || to->isMemberPointer())
      c.standard.from = u.types.get(TypeKind::NullPtr);
    return c;
  }
  if (items.size() == 1 && !cx.node(items[0]).is(NodeKind::BracedList))
    return conversionTo(cx, items[0], to);
  return c;
}

Conversion Overloading::conversionTo(const Cx &cx, NodeId e, QualType to, bool may_be_open) {
  Conversion c;
  if (e == Bad)
    return c;
  const Node n = cx.node(e);
  if (n.is(NodeKind::BracedList))
    return listConversion(cx, e, to);
  if (n.is(NodeKind::Designator))
    return conversionTo(cx, n.a, to);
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
    c.standard = standardConversion(cx, e, value);
    if (c.standard) {
      c.kind = Conversion::Standard;
      return c;
    }
    if (cx.is_nested_conversion || (!value->isRecord() && !n.type->isRecord()))
      return c;
    if (may_be_open)
      return {.kind = Conversion::User, .is_open = true};
    return userConversion(cx, e, value, false);
  }

  const QualType target = to.element();
  const bool is_lvalue_reference = to->isLValueReference();
  QualType from = n.type;
  if (from->kind == TypeKind::Overload) {
    if (Function *f = target->isFunction() ? functionOfType(cx, e, target) : nullptr;
        f && !isAmbiguousAddress(cx, *f, e, target)) {
      c.kind = Conversion::Standard;
      c.standard = {.rank = StandardConversion::Exact, .is_reference = true, .from = u.decls.typeOf(*f), .to = target};
      c.standard.is_rvalue_reference = !is_lvalue_reference, c.standard.binds_function = true;
      return c;
    }
    if (target->isFunction() || (is_lvalue_reference && !target.isConst()))
      return c;
  }
  const bool is_lvalue = n.isLValue() && !n.isXValue();
  const bool is_related =
      target->canonical == from->canonical || (from->kind != TypeKind::Overload && isReferenceRelated(target, from));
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
  // [over.ics.ref]/4: that `int &` cannot bind to a bit-field does not matter here.
  if (is_lvalue_reference && is_lvalue && is_compatible)
    return bind();
  if (!is_related && from->isRecord() && !cx.is_nested_conversion) {
    if (may_be_open)
      return {.kind = Conversion::User, .is_open = true};
    c = userConversion(cx, e, to, cx.is_copied_directly, /*only_values=*/false,
                       /*is_ranking=*/true);
    if (!c && is_lvalue_reference && topQuals(target) == QualType::Const) {
      c = userConversion(cx, e, u.types.referenceTo(target, true), cx.is_copied_directly, /*only_values=*/false,
                         /*is_ranking=*/true);
      c.standard.is_rvalue_reference = false, c.standard.binds_rvalue = true;
    }
    // [over.ics.ref]: here only what the reference binds to itself counts, a value for a temporary does not.
    // As in clang, nor does an object of a derived class for an rvalue reference: another function may be better.
    const QualType given = c.function ? c.function->type.element() : QualType();
    const QualType object = given && given->isReference() ? given.element() : given;
    if (c && (!given || ((given->isReference() || given->isRecord()) && isReferenceCompatible(target, object) &&
                         (is_lvalue_reference || isSimilar(target, object)))))
      return c;
    c = {};
  }
  if (is_lvalue_reference && topQuals(target) != QualType::Const)
    return c;
  if (is_compatible && (!is_lvalue || target->isFunction()))
    return bind();
  // A temporary. One that is related would lose a qualifier, or hide that an lvalue is not moved. But it can have more
  // qualifiers inside, as for "const int *&&" and an int *.
  const bool is_wrong = is_lvalue_reference ? !is_compatible : is_lvalue || (topQuals(from) & ~topQuals(target));
  if (is_related && is_wrong)
    return c;
  c = conversionTo(cx, e, u.types.unqualified(target), may_be_open);
  // Nor does an rvalue reference bind a copy of the object that a function gives.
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

int Overloading::compareStandard(const StandardConversion &a, const StandardConversion &b) {
  if (a.rank != b.rank)
    return a.rank < b.rank ? 1 : -1;
  if (a.is_to_bool != b.is_to_bool)
    return b.is_to_bool ? 1 : -1;
  if (a.is_deprecated != b.is_deprecated)
    return b.is_deprecated ? 1 : -1;
  if (a.is_to_underlying != b.is_to_underlying && a.rank == StandardConversion::Promotion)
    return a.is_to_underlying ? 1 : -1;
  // Only one may need more qualifiers behind the pointer: a reference to an array does not, or one of the results of
  // two conversion functions.
  auto is_qualified = [&](const StandardConversion &c) {
    const QualType to = c.to->isReference() ? c.to.element() : c.to;
    const QualType from = c.from->isArray() ? u.types.pointerTo(c.from.element()) : c.from;
    return ((to->isPointer() && from->isPointer()) || (to->isMemberPointer() && from->isMemberPointer())) &&
           !isSameUnqualified(from, to);
  };
  if (a.is_reference && b.is_reference && !a.is_plain_object && !b.is_plain_object) {
    if (a.rank == StandardConversion::Exact && is_qualified(a) != is_qualified(b))
      return is_qualified(b) ? 1 : -1;
  }
  // [over.ics.rank]: only where the types are equally good.
  auto compare_values = [&] {
    const bool are_bound = a.is_reference && b.is_reference && !a.is_plain_object && !b.is_plain_object &&
                           a.is_rvalue_reference != b.is_rvalue_reference;
    if (are_bound && a.binds_function && b.binds_function)
      return a.is_rvalue_reference ? -1 : 1;
    if (are_bound && a.binds_rvalue && b.binds_rvalue)
      return a.is_rvalue_reference ? 1 : -1;
    return 0;
  };
  if (!a.to || !b.to || !a.from || !b.from)
    return compare_values();
  // [over.ics.rank]: `const D *` => `const B *` is a proper subsequence of `D *` => `const B *`, which also adds a
  // qualifier. The same holds for `void *`, for pointers to members and for a conversion from nullptr_t.
  auto converts_pointer = [](const StandardConversion &c) {
    return c.is_to_void || c.is_derived_to_base || c.from->kind == TypeKind::NullPtr;
  };
  if (a.rank == StandardConversion::Conversion && converts_pointer(a) && converts_pointer(b) && isSimilar(a.to, b.to)) {
    auto adds_qualifier = [&](const StandardConversion &c) {
      const QualType to = c.to->isReference() ? c.to.element() : c.to;
      if (c.from->isMemberPointer() && to->isMemberPointer())
        return !isSame(c.from.element(), to.element());
      return c.from->isPointer() && to->isPointer() && topQuals(c.from.element()) != topQuals(to.element());
    };
    if (adds_qualifier(a) != adds_qualifier(b))
      return adds_qualifier(b) ? 1 : -1;
  }
  if (a.rank == StandardConversion::Conversion && (a.is_derived_to_base || a.is_to_void) &&
      (b.is_derived_to_base || b.is_to_void)) {
    // `D *` => `B *` is better than `D *` => `void *`.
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
  if (const int c = compare_values())
    return c;
  auto is_null = [](QualType t) { return t->kind == TypeKind::NullPtr || t->isInteger(); };
  // They differ only in qualifiers: fewer are better.
  if (a.is_reference && b.is_reference) {
    if (isSameUnqualified(a.to, b.to) || isSimilar(a.to, b.to)) {
      const unsigned qa = topQuals(a.to), qb = topQuals(b.to);
      // Neither `const int (&)[3]` nor `int (&)[]` is better.
      if (qa != qb && a.to->is_unbounded == b.to->is_unbounded)
        return !(qa & ~qb) ? 1 : !(qb & ~qa) ? -1 : 0;
      if (!isSame(u.types.unqualified(a.to), u.types.unqualified(b.to)) && !is_null(a.from)) {
        const bool ab = addsQualifiers(a.to, b.to), ba = addsQualifiers(b.to, a.to);
        return ab == ba ? 0 : ab ? 1 : -1;
      }
    }
    return 0;
  }
  auto to_function = [](QualType t) { return (t->isPointer() || t->isMemberPointer()) && t.element()->isFunction(); };
  // Two targets for the address of an overload set can choose different functions.
  auto drops_noexcept = [&](const StandardConversion &c) {
    return to_function(c.from) && to_function(c.to) && c.from.element().isNoexcept() && !c.to.element().isNoexcept();
  };
  if (u.types.has_noexcept_types && a.rank == StandardConversion::Exact && drops_noexcept(a) != drops_noexcept(b))
    return drops_noexcept(b) ? 1 : -1;
  if (((a.to->isPointer() && b.to->isPointer()) || (a.to->isMemberPointer() && b.to->isMemberPointer())) &&
      !is_null(a.from) && !is_null(b.from) && !isSameUnqualified(a.to, b.to) && isSimilar(a.to, b.to)) {
    const bool ab = addsQualifiers(a.to.element(), b.to.element()), ba = addsQualifiers(b.to.element(), a.to.element());
    return ab == ba ? 0 : ab ? 1 : -1;
  }
  if (a.rank == StandardConversion::Exact && is_qualified(a) != is_qualified(b))
    return is_qualified(b) ? 1 : -1;
  return 0;
}

int Overloading::compareConversions(const Conversion &a, const Conversion &b) {
  if (a.array && b.array && isSame(a.array.element(), b.array.element())) {
    if (a.num_elements != b.num_elements)
      return a.num_elements < b.num_elements ? 1 : -1;
    if (a.array->is_unbounded != b.array->is_unbounded)
      return b.array->is_unbounded ? 1 : -1;
  }
  if (a.kind != b.kind)
    return a.kind < b.kind ? 1 : -1;
  if (a.is_initializer_list != b.is_initializer_list)
    return a.is_initializer_list ? 1 : -1;
  if (a.kind == Conversion::Standard)
    return compareStandard(a.standard, b.standard);
  if (a.kind == Conversion::User && a.function == b.function && !a.is_ambiguous && !b.is_ambiguous)
    return compareStandard(a.standard, b.standard);
  return 0;
}

// Whether one is the same operator, also of a template, with the operands turned around.
static bool areReversed(const Candidate &a, const Candidate &b) {
  auto tree_of = [](const Candidate &c) {
    return c.function && c.function->instance && c.function->instance->from ? as<Tmpl>(c.function->instance->from)->tree
                                                                            : nullptr;
  };
  return a.is_reversed != b.is_reversed && (a.function == b.function || (tree_of(a) && tree_of(a) == tree_of(b)));
}

int Overloading::compareCandidates(const Candidate &a, const Candidate &b) {
  auto is_static = [](const Function &f) { return f.is_static_member && !f.hasExplicitObject(); };
  bool is_better = false, is_worse = false, is_deprecated = false, is_other_deprecated = false;
  const size_t count = std::min(a.conversions.size(), b.conversions.size());
  for (size_t i = 0; i != count; ++i) {
    is_deprecated |= a.conversions[i].standard.is_deprecated;
    is_other_deprecated |= b.conversions[i].standard.is_deprecated;
    // [over.best.ics.general]/8: the object of a static function is neither better nor worse than other standard
    // conversions, but better than a user-defined one to an explicit object parameter.
    if (i == 0 && a.function && b.function && a.function->parent && b.function->parent &&
        a.conversions[0].kind == b.conversions[0].kind && (is_static(*a.function) || is_static(*b.function)) &&
        (a.conversions[0].standard.is_plain_object || b.conversions[0].standard.is_plain_object))
      continue;
    const int c = compareConversions(a.conversions[i], b.conversions[i]);
    is_better |= c > 0, is_worse |= c < 0;
  }
  // A function that takes a string literal as "char *" is not viable since C++11, and only called if no other one is.
  if (is_deprecated != is_other_deprecated)
    return is_other_deprecated ? 1 : -1;
  if (is_better != is_worse)
    return is_better ? 1 : -1;
  // `a == b` with a member `bool operator==(const A &)` that is not const is ambiguous with its reversed form in C++20.
  // Like clang and g++, use the form that is not reversed, as an extension.
  if (is_better && !areReversed(a, b))
    return 0;
  if (a.result && b.result)
    if (int c = compareStandard(a.result, b.result))
      return c;
  // A built-in operator is better than a specialization of a template or a rewritten candidate. [over.match.oper]/3: it
  // is no candidate next to a non-member function with the same parameters.
  auto compare_with_builtin = [&](const Candidate &c, const Candidate &builtin) {
    const Function &f = *c.function;
    if (f.instance && f.instance->from)
      return -1;
    const std::span<const QualType> params = f.type->canonical->params;
    bool is_hidden = !f.parent;
    for (size_t i = 0; i != params.size() && is_hidden; ++i)
      is_hidden = isSame(params[i], builtin.builtin[c.is_reversed ? params.size() - 1 - i : i]);
    return is_hidden ? 1 : c.is_rewritten ? -1 : 0;
  };
  if (!a.function || !b.function)
    return a.function ? compare_with_builtin(a, b) : b.function ? -compare_with_builtin(b, a) : 0;
  if (a.is_direct != b.is_direct)
    return a.is_direct ? 1 : -1;
  if (const int c = comparePackUse(*a.function, *b.function))
    return c;
  auto template_of = [](const Candidate &c) {
    const Template *t = c.guide ? c.guide : c.function->instance ? c.function->instance->from : nullptr;
    // A guide in a class is one of an empty list.
    return t && t->is_guide && t->params.empty() ? nullptr : t;
  };
  const Template *const x = template_of(a), *const y = template_of(b);
  if (!x != !y)
    return y ? 1 : -1;
  const bool is_reversed = a.is_reversed != b.is_reversed;
  if (x && x != y)
    if (const int c = compareTemplates(*x, *y, is_reversed, count))
      return c;
  // Constraints only tell apart what has the same parameters.
  const Function &f = x ? *x->function : *a.function, &g = y ? *y->function : *b.function;
  std::vector<QualType> p = u.deduction.comparedParams(f, g), q = u.deduction.comparedParams(g, f);
  const bool are_templates = x && y;
  // [temp.func.order]: the parameters of templates correspond by position, also if one candidate is reversed.
  if (is_reversed && !are_templates)
    std::reverse(q.begin(), q.end());
  // The types of the objects are in `p` and `q` unless both are members.
  const bool has_same_object = is_reversed || f.is_static_member || g.is_static_member || !f.parent || !g.parent ||
                               (are_templates ? haveCorrespondingObjects(f, g) : hasSameObject(f, g));
  // [temp.func.order]: neither of "operator T()" and "operator const T &()" is better by its constraints.
  const bool has_same_result =
      !are_templates || f.function_kind != FunctionKind::Conversion || isSame(f.type.element(), g.type.element());
  auto class_of = [](const Function *f) {
    while (f->inherited())
      f = f->inherited();
    return f->parent;
  };
  // Functions that are not made from templates have to be direct members of the same class, which an inherited
  // constructor is not. The parameters of templates have to be equivalent, also those that no parameter of the function
  // names.
  if (has_same_object && has_same_result &&
      (are_templates ? std::ranges::equal(x->params, y->params, Templates::isEquivalentParam)
                     : class_of(&f) == class_of(&g)) &&
      std::ranges::equal(p, q, [&](QualType s, QualType u) { return isSame(s, u); }))
    if (const int c = u.deduction.compareConstraints(*a.function, *b.function, a.guide_class, b.guide_class))
      return c;
  if (a.is_rewritten != b.is_rewritten)
    return b.is_rewritten ? 1 : -1;
  if (a.is_reversed != b.is_reversed)
    return b.is_reversed ? 1 : -1;
  // [over.match.best.general]/2.7: a constructor is better than one of a base with the same parameters. All of them are
  // members of the class if it inherits them.
  if (a.function->function_kind == FunctionKind::Constructor && b.function->parent) {
    const Record *const c = class_of(a.function), *const d = class_of(b.function);
    const bool is_derived = c != d && isDerivedFrom(*c, *d);
    if (is_derived || (c != d && isDerivedFrom(*d, *c))) {
      const std::span<const QualType> s = a.function->type->params, t = b.function->type->params;
      const auto are_same = [&](QualType x, QualType y) { return isSame(x, y); };
      if (std::ranges::equal(s.first(std::min(count, s.size())), t.first(std::min(count, t.size())), are_same))
        return is_derived ? 1 : -1;
    }
  }
  if (a.guide_rank != b.guide_rank)
    return a.guide_rank > b.guide_rank ? 1 : -1;
  if (const int c = compareEnableIf(*a.function, *b.function))
    return c;
  return int(as<Fn>(a.function)->numSizes() != 0) - int(as<Fn>(b.function)->numSizes() != 0);
}

const Candidate *Overloading::bestCandidate(const SmallVector<Candidate> &candidates, bool &is_ambiguous) {
  const Candidate *best = nullptr;
  for (const Candidate &c : candidates)
    if (!best || compareCandidates(c, *best) > 0)
      best = &c;
  is_ambiguous = false;
  for (const Candidate &c : candidates)
    if (&c != best && (!c.function || c.function != best->function || c.is_reversed != best->is_reversed) &&
        compareCandidates(*best, c) <= 0) {
      is_ambiguous = true;
      return nullptr;
    }
  return best;
}

//===----------------------------------------------------------------------===//
// Candidates
//===----------------------------------------------------------------------===//

bool Overloading::hidesInherited(const Decl &own, const Decl &other) {
  const Function *f = signatureOf(own), *g = signatureOf(other);
  if (own.kind != other.kind || !f || !g ||
      !u.decls.isSameClause(const_cast<Fn &>(as<Fn>(*f)), const_cast<Fn &>(as<Fn>(*g))))
    return false;
  // [basic.scope.scope]/4: the objects only count if neither is static.
  const bool skips_f = f->hasExplicitObject(), skips_g = g->hasExplicitObject();
  if ((skips_f || !f->is_static_member) && (skips_g || !g->is_static_member) && !haveCorrespondingObjects(*f, *g))
    return false;
  if (own.kind == DeclKind::Function)
    return Declarations::sameParams(f->type, g->type, skips_f, skips_g);
  // [namespace.udecl]/11 only hides templates with equivalent template-heads. C++11 to C++20 do not mention the
  // template parameters, so they count only if one template has constraints or an explicit object, as in clang.
  auto &x = u.templates.templateOf(own), &y = u.templates.templateOf(other);
  if ((x.has_constraint || x.has_requires_clause || y.has_constraint || y.has_requires_clause || skips_f || skips_g) &&
      !u.templates.isSameParams(x, y))
    return false;
  const FunctionTree *a = as<Fn>(f)->tree, *b = as<Fn>(g)->tree;
  return a && b && u.decls.isSameFunction(*a, as<Fn>(f)->env, *b, as<Fn>(g)->env, skips_f, skips_g);
}

static bool isExternC(const Decl &d) { return d.kind == DeclKind::Function && as<Function>(d).is_extern_c; }

bool Overloading::isSameEntity(const Decl &d, const Decl &e) {
  if (&d == &e)
    return true;
  return isExternC(d) && isExternC(e) && signatureOf(d) && signatureOf(e) && isSame(d.type, e.type);
}

void Overloading::addOverloads(std::span<Decl *const> found, SmallVector<Decl *> &out, bool keeps_using) {
  size_t n = out.size();
  for (Decl *d : out)
    targetOf(d)->is_listed = true;
  for (Decl *named : found)
    if (Decl *const d = targetOf(named); isFunctionLike(d) && !std::exchange(d->is_listed, true))
      out.push_back(keeps_using ? named : d);
  for (Decl *d : out)
    targetOf(d)->is_listed = false;
  for (size_t i = n; i != out.size(); ++i) {
    const Decl *const d = targetOf(out[i]);
    auto is_same = [&](Decl *o) { return isSameEntity(*targetOf(o), *d); };
    if (!isExternC(*d) || std::none_of(out.begin(), out.begin() + n, is_same))
      out[n++] = out[i];
  }
  out.resize(n);
}

void Overloading::collectOverloads(std::span<Decl *const> found, SmallVector<Decl *> &out, bool keeps_using) {
  auto parent_of = [](const Decl *d) -> const Record * {
    if (d->kind == DeclKind::Function)
      return as<Function>(d)->parent;
    return d->scope && d->scope->kind == DeclScope::Class ? as<Record>(d->scope->owner) : nullptr;
  };
  auto is_conversion = [](const Decl *d) {
    return d->kind == DeclKind::Function && as<Function>(d)->function_kind == FunctionKind::Conversion;
  };
  // Each function counts, unless it is hidden or using-declarations or namespaces repeat some.
  if (std::ranges::none_of(
          found, [](Decl *d) { return targetOf(d) != d || !isFunctionLike(d) || d->is_hidden || isExternC(*d); }))
    return Lookup::addNew(out, found);
  // Only members hide others.
  if (std::ranges::none_of(found, [&](Decl *d) { return parent_of(targetOf(d)); }))
    return addOverloads(found, out, keeps_using);
  for (Decl *named : found) {
    Decl *const d = targetOf(named);
    // An implicit function that moves and is deleted does not count.
    if (!isFunctionLike(d) || (d->is_hidden && parent_of(d)))
      continue;
    auto is_same = [&](Decl *other) { return isSameEntity(*targetOf(other), *d); };
    // One of the class hides one with the same parameters that a using-declaration names.
    auto hides = [&](Decl *other) {
      const Decl *const o = targetOf(other);
      const Record *const own = parent_of(o), *const inherited = parent_of(d);
      return own && inherited && own != inherited && o->kind == d->kind &&
             u.decls.completeBases(as<Class>(const_cast<Record &>(*own))) && isDerivedFrom(*own, *inherited) &&
             hidesInherited(*o, *d);
    };
    if (std::ranges::none_of(out, is_same) && (is_conversion(d) || std::ranges::none_of(found, hides)))
      out.push_back(keeps_using ? named : d);
  }
}

static constexpr Conversion without_object = {.kind = Conversion::Standard,
                                              .standard = {.rank = StandardConversion::Exact, .is_plain_object = true}};

std::string ordinal(size_t i) {
  const size_t n = i + 1, last = n / 10 % 10 == 1 ? 0 : n % 10;
  return std::to_string(n) + (last == 1 ? "st" : last == 2 ? "nd" : last == 3 ? "rd" : "th");
}

void Overloading::rejectConversion(const Cx &cx, NodeId arg, QualType to, size_t i) {
  u.reject(false, [&] {
    return "no known conversion from '" + u.print(shownType(cx, arg)) + "' to '" + u.print(to) + "' for " + ordinal(i) +
           " argument";
  });
}

void Overloading::rejectMatch(const Cx &cx, NodeId arg, size_t i) {
  u.reject(true, [&] {
    return "could not match '" + u.print(cx.typeOf(arg)) + "' with the type of the parameter for " + ordinal(i) +
           " argument";
  });
}

void Overloading::rejectCount(const Function &f, size_t num_args) {
  u.reject(false, [&] {
    const std::span<const QualType> params = f.type.raw()->params;
    const size_t num_params = params.size() - as<Fn>(f).numSizes();
    const bool has_end = !f.type->is_variadic && (params.empty() || params.back()->kind != TypeKind::PackExpansion);
    u.rejection.has_wrong_count = true;
    const size_t n = num_args < f.num_required ? f.num_required : num_params;
    return std::string("requires ") +
           (has_end && f.num_required == num_params ? ""
            : num_args < f.num_required             ? "at least "
                                                    : "at most ") +
           std::to_string(n) + (n == 1 ? " argument" : " arguments") + ", but " + std::to_string(num_args) +
           (num_args == 1 ? " was provided" : " were provided");
  });
}

static std::string describeCandidate(const Function &f) {
  std::string kind = f.function_kind == FunctionKind::Constructor ? "constructor" : "function";
  if (f.is_implicit && f.special != SpecialMember::None)
    kind += " (the implicit " + Operators::nameOf(f.special) + ")";
  return kind + (as<Fn>(f).tmpl ? " template" : "");
}

// The notes for the candidates of a call that failed: why each cannot be called, or if the call is ambiguous, where
// they are. Empty if errors are not printed.
Notes Overloading::explain(const Cx &cx, std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                           std::span<const TemplateArg> explicit_args, bool with_explicit, bool is_address,
                           bool is_ambiguous) {
  if (cx.errors->isQuiet() || cx.failed() || u.rejection.is_wanted)
    return {};
  // Those with a wrong number of arguments come last.
  std::vector<Notes> candidate_notes, with_wrong_count;
  for (Decl *named : found) {
    Decl *const d = targetOf(named);
    const Function *const signature = isFunctionLike(d) ? signatureOf(*d) : nullptr;
    if (!signature)
      continue;
    SmallVector<Candidate> candidates;
    // This can be a part of another conversion, whose nesting goes on.
    Unit::Rejection rejection = std::exchange(u.rejection, {.is_wanted = true, .may_retry = true, .keeps_error = true});
    {
      Attempt attempt(cx);
      addCandidates(attempt.cx, {&d, 1}, object, args, explicit_args, with_explicit, candidates, is_address);
    }
    std::swap(rejection, u.rejection);
    if (candidates.empty() == is_ambiguous)
      continue;
    Notes &notes = (rejection.has_wrong_count ? with_wrong_count : candidate_notes).emplace_back();
    notes.push_back({d->loc, "candidate " +
                                 (rejection.is_ignored ? "template ignored" : describeCandidate(*signature)) +
                                 (is_ambiguous || rejection.is_ignored ? "" : " not viable") +
                                 (rejection.reason.empty() ? "" : ": " + rejection.reason)});
    notes.insert(notes.end(), rejection.details.begin(), rejection.details.end());
  }
  candidate_notes.insert(candidate_notes.end(), with_wrong_count.begin(), with_wrong_count.end());
  Notes all;
  for (size_t i = 0; i != std::min(candidate_notes.size(), Unit::max_notes); ++i)
    all.insert(all.end(), candidate_notes[i].begin(), candidate_notes[i].end());
  if (candidate_notes.size() > Unit::max_notes)
    all.push_back({0, std::to_string(candidate_notes.size() - Unit::max_notes) + " more candidates are not shown"});
  return all;
}

// The notes for an ambiguous call: the candidates that no other one beats. `op` names built-in operators, which are at
// `loc`. Empty if errors are not printed.
Notes Overloading::explainTie(const Cx &cx, std::span<const Candidate> candidates, std::string_view op, SourceLoc loc) {
  if (cx.errors->isQuiet() || cx.failed() || u.rejection.is_wanted)
    return {};
  Notes notes;
  size_t n = 0;
  for (const Candidate &c : candidates) {
    if (std::ranges::any_of(candidates, [&](const Candidate &o) { return compareCandidates(o, c) > 0; }) ||
        ++n > Unit::max_notes)
      continue;
    if (c.function)
      notes.push_back({c.function->loc, "candidate " + describeCandidate(*c.function) +
                                            (c.is_reversed ? " (with reversed parameter order)" : "")});
    else if (c.builtin[0])
      notes.push_back({loc, "built-in candidate operator" + std::string(op) + "(" + u.print(c.builtin[0]) +
                                (c.builtin[1] ? ", " + u.print(c.builtin[1]) : "") + ")"});
    else
      notes.push_back({c.conversions[0].function->loc,
                       "conversion candidate of type '" + u.print(c.conversions[0].function->type.element()) + "'"});
  }
  if (n > Unit::max_notes)
    notes.push_back({0, std::to_string(n - Unit::max_notes) + " more candidates are not shown"});
  return notes;
}

// Returns the object as written: x.B::f() converts x to B in advance if its class has several bases with f. If x is a
// prvalue, the temporary for it is dropped, too.
NodeId Overloading::writtenObject(const Cx &cx, NodeId object) {
  auto is_added = [&](const Node &n) {
    return (n.is(NodeKind::ToBase) || n.is(NodeKind::CompoundLiteral)) && n.flags & Node::Implicit;
  };
  while (is_added(cx.node(object)))
    object = cx.node(object).a;
  return object;
}

bool Overloading::makeCandidate(const Cx &cx, Function &f, NodeId object, std::span<const NodeId> args, Candidate &c,
                                bool may_be_open) {
  const size_t num_params = f.type->params.size() - as<Fn>(f).numSizes();
  SmallVector<NodeId> all;
  const bool has_explicit_object = object != NodeId::None && f.hasExplicitObject();
  if (has_explicit_object) {
    all.push_back(writtenObject(cx, object));
    all.insert(all.end(), args.begin(), args.end());
    args = all;
  }
  // The constraints of a function that cannot take the arguments may not even make sense.
  if (args.size() < f.num_required || (args.size() > num_params && !f.type->is_variadic))
    return rejectCount(f, args.size()), false;
  if (const Tmpl *t = Templates::clauseOf(f) ? as<Fn>(f).tmpl : nullptr; t && t->function)
    for (size_t i = 0; i != std::min({args.size(), num_params, t->function->type->params.size()}); ++i) {
      const QualType p = t->function->type->params[i];
      if (p->is_dependent || p->kind == TypeKind::PackExpansion)
        break;
      if (!conversionTo(cx, args[i], f.type.raw()->params[i]))
        return rejectConversion(cx, args[i], f.type.raw()->params[i], i), false;
    }
  if (!u.deduction.satisfiesConstraints(f))
    return u.templates.rejectUnsatisfied(false, [&] { u.deduction.satisfiesConstraints(f); }), false;
  if (f.inherited() && args.size() == 1 && num_params && f.type->params[0]->isReference()) {
    // An inherited constructor does not copy objects of the derived class.
    const QualType p = f.type->params[0].element();
    if (p->isRecord() && isReferenceRelated(f.inherited()->parent->type, p) && isReferenceRelated(p, f.parent->type))
      return false;
  }
  c.function = &f;
  c.conversions.clear();
  c.conversions.reserve(args.size() + 1);
  // The first conversion of a member is that of the object.
  if (f.parent && f.function_kind != FunctionKind::Constructor && !has_explicit_object) {
    if (object == NodeId::None) {
      // Without an object only its name can be used, which is an error if a function is chosen that is not static.
      c.conversions.push_back(without_object);
    } else {
      Conversion o = objectConversion(cx, object, f);
      if (!o) {
        u.reject(false, [&] {
          return "'this' argument has type '" + u.print(cx.typeOf(object)) + "', but the function is " +
                 (f.type->ref_qualifier ? "for another value category" : "not marked const");
        });
        return false;
      }
      c.conversions.push_back(o);
    }
  }
  return addConversions(cx, f.type.raw()->params.first(num_params), args, c, may_be_open);
}

bool Overloading::addConversions(const Cx &cx, std::span<const QualType> params, std::span<const NodeId> args,
                                 Candidate &c, bool may_be_open) {
  for (size_t i = 0; i != args.size(); ++i) {
    Conversion a;
    if (i < params.size())
      a = conversionTo(cx, args[i], params[i], may_be_open);
    else if (!cx.typeOf(args[i])->isVoid())
      a.kind = Conversion::Ellipsis;
    if (!a || cx.failed()) {
      if (i < params.size())
        rejectConversion(cx, args[i], params[i], i);
      return false;
    }
    c.conversions.push_back(a);
  }
  return true;
}

bool Overloading::addSurrogates(const Cx &cx, NodeId object, std::span<const NodeId> args,
                                SmallVector<Candidate> &candidates) {
  const Record &r = *cx.typeOf(object)->record;
  // That of a closure takes what its operator() takes, but also for a const object if that is mutable.
  if (r.is_lambda && !candidates.empty())
    return false;
  SmallVector<Decl *> conversions;
  collectConversions(cx, r, conversions);
  bool has_surrogate = false;
  for (Decl *d : conversions) {
    if (d->kind != DeclKind::Function || !u.decls.typed(as<Fn>(*d)))
      continue;
    auto &f = as<Fn>(*d);
    // operator auto() { return &g; }
    if (!f.is_explicit && u.init.containsAuto(f.type.element()) && !u.decls.result(f, cx, cx.locOf(object)))
      continue;
    QualType to = f.type.element();
    if (to->isReference())
      to = to.element();
    if (to->isPointer())
      to = to.element();
    if (f.is_explicit || !to->isFunction())
      continue;
    has_surrogate = true;
    if (args.size() < to->params.size() || (args.size() > to->params.size() && !to->is_variadic) ||
        !u.deduction.satisfiesConstraints(f))
      continue;
    Candidate c;
    c.conversions.push_back(objectConversion(cx, object, f));
    if (!c.conversions[0])
      continue;
    c.conversions[0].kind = Conversion::User, c.conversions[0].function = &f;
    if (addConversions(cx, to.raw()->params, args, c))
      candidates.push_back(std::move(c));
  }
  return has_surrogate;
}

bool Overloading::isEnabled(const Cx &cx, Function &f, std::span<const NodeId> args, bool is_call) {
  const FunctionTree *with = nullptr;
  const SmallVector<ExprTree *> values = enableIf(as<Fn>(f).tree, &with);
  if (std::ranges::all_of(values, [](const ExprTree *e) { return e->kind == ExprKind::Bool && e->is_true; }))
    return true;
  Fn *&condition = u.enable_conditions[&f];
  if (!condition) {
    // A function with the same parameters that returns whether all of them hold.
    Fn &own = as<Fn>(f);
    ExprTree *value = values[0];
    for (ExprTree *const e : std::span(values).subspan(1)) {
      auto *both = u.arena.create<OperationTree>();
      both->kind = ExprKind::Binary, both->op = Tok::AmpAmp, both->extent = value->extent;
      both->mask = value->mask | e->mask, both->a() = value, both->b() = e;
      value = both;
    }
    u.decls.makeParameters(own);
    auto *result = u.arena.create<StmtTree>();
    result->kind = StmtKind::Return, result->extent = value->extent, result->value = value;
    auto *tree = u.arena.create<FunctionTree>(*with);
    tree->body = u.arena.create<StmtTree>();
    tree->body->kind = StmtKind::Block, tree->body->extent = value->extent,
    tree->body->list = u.arena.copy(std::span<StmtTree *const>(&result, 1));
    tree->inits = {}, tree->ownRare(u.arena).next_declaration = nullptr, tree->definition = tree,
    tree->is_body_waiting = false;
    tree->is_definition = true, tree->is_defaulted = tree->is_deleted = tree->has_function_try = false;
    condition = u.arena.create<Fn>(own);
    condition->tree = tree, u.condition_trees.emplace(condition, with);
    condition->checked = State::Unknown, condition->exception_known = State::Known;
    condition->tmpl = nullptr, condition->instance = nullptr, condition->body = nullptr;
    condition->symbol = 0, condition->name_number = 0;
    condition->name = u.lookup.special("{enable_if}");
    condition->type = u.types.function(u.types.get(TypeKind::Bool), f.type.raw()->params, true, f.type->is_variadic);
    condition->attrs = {};
    condition->function_kind = FunctionKind::Plain, condition->special = SpecialMember::None;
    condition->is_static_member = condition->is_constexpr = condition->is_condition = true;
    condition->is_defined = condition->is_inline = true;
    condition->is_defaulted = condition->is_deleted = condition->is_virtual = false;
    condition->is_used = condition->is_emitted = condition->is_body_parsed = false;
    condition->access = Access::Public;
  }
  Attempt attempt(cx);
  const Cx inner = attempt.cx.unevaluated();
  ConstantValue v;
  NodeId call;
  if (is_call)
    call = u.operators.buildCall(inner, *condition, NodeId::None, args, f.loc);
  else
    call = u.operators.finishCall(inner,
                                  u.nodes.add(inner, NodeKind::Decay, u.types.pointerTo(condition->type), f.loc,
                                              u.nodes.reference(inner, condition, f.loc)),
                                  condition->type, {}, f.loc);
  return call != Bad && !attempt.failed() && u.constants.evaluate(inner, inner.body(), call, v) && v.bits;
}

// Whether each argument is used as it is, so that no template is better. As in clang, a list only counts for a
// reference or an aggregate.
bool Overloading::isPerfect(const Cx &cx, const Candidate &c, std::span<const NodeId> args) {
  for (size_t i = 0, first = c.conversions.size() - args.size(); i != c.conversions.size(); ++i) {
    const Conversion &a = c.conversions[i];
    const StandardConversion &s = a.standard;
    if (a.kind != Conversion::Standard || a.is_initializer_list || a.array || s.rank != StandardConversion::Exact ||
        !s.from || !s.to)
      return false;
    if (s.is_reference ? !isSame(s.from, s.to) || (s.binds_rvalue && !s.is_rvalue_reference)
                       : !isSameUnqualified(s.from, s.to))
      return false;
    if (i >= first && cx.node(args[i - first]).is(NodeKind::BracedList) && !s.is_reference &&
        !(s.to->isRecord() && s.to->record->is_aggregate))
      return false;
  }
  return true;
}

const Cx &Overloading::argumentsOf(const Cx &cx, const Function &f, std::span<const NodeId> args, bool is_direct,
                                   std::optional<Cx> &changed) {
  bool is_copied = false;
  if (is_direct && args.size() == 1 && f.function_kind == FunctionKind::Constructor && !f.type->params.empty() &&
      f.type->params[0]->isReference() && cx.typeOf(args[0])->isRecord()) {
    const QualType object = f.type->params[0].element();
    is_copied = object->isRecord() && object->record == f.parent;
  }
  if (is_copied == cx.is_copied_directly)
    return cx;
  changed.emplace(cx).is_copied_directly = is_copied;
  return *changed;
}

void Overloading::addCandidates(const Cx &cx, std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                                std::span<const TemplateArg> explicit_args, bool with_explicit,
                                SmallVector<Candidate> &candidates, bool is_address, bool is_copy_list) {
  const Unit::Nesting nesting(u);
  SmallVector<Decl *> targets;
  targets.reserve(found.size());
  for (Decl *named : found)
    if (Decl *d = targetOf(named); isFunctionLike(d) && !std::exchange(d->is_listed, true))
      targets.push_back(d);
  for (Decl *d : targets)
    d->is_listed = false;
  // The templates come last: as in clang, they are not looked at if a perfect match is the best function, and nothing
  // in them can be an error.
  std::ranges::stable_partition(targets, [](const Decl *d) { return d->kind != DeclKind::Template; });
  bool has_perfect = false;
  candidates.reserve(candidates.size() + targets.size());
  const size_t first = candidates.size();
  auto is_open = [](const Candidate &c) { return std::ranges::any_of(c.conversions, &Conversion::is_open); };
  bool has_open = false;
  Candidate c;
  for (Decl *d : targets) {
    if (has_perfect && d->kind == DeclKind::Template) {
      bool is_ambiguous;
      if (bestCandidate(candidates, is_ambiguous))
        break;
      has_perfect = false;
    }
    Function *f;
    const Function *const signature = signatureOf(*d);
    if (!signature) {
      if (cx.failed())
        return;
      continue;
    }
    const bool has_object = is_address && signature->parent && !signature->is_static_member;
    if (has_object && args.empty())
      continue;
    const NodeId self = has_object ? args[0] : object;
    const std::span<const NodeId> operands = args.subspan(has_object);
    if (d->kind == DeclKind::Template) {
      if (signature->is_explicit && !with_explicit && !Classes::isConstrained(*signature))
        continue;
      f = u.deduction.call(cx, u.templates.templateOf(*d), explicit_args, self, operands);
    } else {
      f = explicit_args.data() ? nullptr : as<Function>(d);
    }
    if (cx.failed())
      return;
    if (!f || (f->is_explicit && !with_explicit) || (object == NodeId::None && f->hasExplicitObject() && !is_address))
      continue;
    // No template makes a constructor that copies by value.
    if (d->kind == DeclKind::Template && f->function_kind == FunctionKind::Constructor && operands.size() == 1 &&
        !f->type->params.empty() && f->type->params[0]->isRecord() && f->type->params[0]->record == f->parent &&
        cx.typeOf(operands[0])->isRecord() &&
        (cx.typeOf(operands[0])->record == f->parent || isDerivedFrom(*cx.typeOf(operands[0])->record, *f->parent)))
      continue;
    std::optional<Cx> changed;
    const bool fits =
        makeCandidate(argumentsOf(cx, *f, operands, with_explicit && !is_copy_list, changed), *f, self, operands, c,
                      /*may_be_open=*/targets.size() > 1 && !has_object);
    if (fits && has_object)
      c.conversions.insert(c.conversions.begin(), without_object);
    has_open |= fits && is_open(c);
    if (fits && (is_open(c) || isEnabled(cx, *f, operands))) {
      has_perfect |=
          d->kind != DeclKind::Template && targets.back()->kind == DeclKind::Template && isPerfect(cx, c, operands);
      candidates.push_back(std::move(c));
    }
    if (cx.failed())
      return;
  }
  if (has_open) {
    // One that is better whatever the open conversions are makes them unnecessary.
    const std::span<Candidate> added = std::span(candidates.data(), candidates.size()).subspan(first);
    // [over.ics.rank]/3.2.3: the object of a function without a ref-qualifier is as good as any reference. A third
    // function can be better than `k`, such as the one that is not reversed, and bind a worse reference than `o`.
    auto beats = [&](const Candidate &k, const Candidate &o) {
      return k.conversions[0].standard.is_plain_object == o.conversions[0].standard.is_plain_object &&
             compareCandidates(k, o) > 0;
    };
    SmallVector<const Candidate *> closed;
    for (const Candidate &k : added)
      if (!is_open(k))
        closed.push_back(&k);
    SmallVector<Candidate *> needed;
    for (Candidate &o : added) {
      if (!is_open(o))
        continue;
      if (std::ranges::any_of(closed, [&](const Candidate *k) { return beats(*k, o); }))
        o.function = nullptr;
      else
        needed.push_back(&o);
    }
    for (Candidate *o : needed) {
      Function &f = *o->function;
      std::optional<Cx> changed;
      if (!makeCandidate(argumentsOf(cx, f, args, with_explicit && !is_copy_list, changed), f, object, args, *o) ||
          !isEnabled(cx, f, args))
        o->function = nullptr;
      if (cx.failed())
        return;
    }
    candidates.erase(
        std::remove_if(candidates.begin() + first, candidates.end(), [](const Candidate &o) { return !o.function; }),
        candidates.end());
  }
  if (object == NodeId::None || candidates.size() - first < 2)
    return;
  const Record *derived = nullptr;
  // All candidates can be members of a base class that a using-declaration names in `derived`.
  for (const Decl *d : found)
    if (d->kind == DeclKind::Using && d->scope && d->scope->kind == DeclScope::Class)
      derived = as<Record>(d->scope->owner);
  for (size_t i = first; i != candidates.size(); ++i)
    if (const Record *r = candidates[i].function->parent; r && (!derived || isDerivedFrom(*r, *derived)))
      derived = r;
  // Functions of classes that are not related are named in a class derived from both.
  for (size_t i = first; i != candidates.size(); ++i)
    if (const Record *r = candidates[i].function->parent; r && r != derived && !isDerivedFrom(*derived, *r))
      derived = cx.typeOf(object)->record;
  countAsMembers(cx, std::span(candidates.data(), candidates.size()).subspan(first), object, derived);
}

// What a using-declaration in the class names counts as a member of it.
void Overloading::countAsMembers(const Cx &cx, std::span<Candidate> candidates, NodeId object, const Record *derived) {
  for (Candidate &c : candidates)
    if (derived && c.function->parent && c.function->parent != derived && !c.function->hasExplicitObject() &&
        c.conversions[0].standard.is_derived_to_base && isDerivedFrom(*derived, *c.function->parent)) {
      StandardConversion &s = c.conversions[0].standard;
      s.is_derived_to_base = cx.typeOf(writtenObject(cx, object))->record != derived;
      s.rank = s.is_derived_to_base ? StandardConversion::Conversion : StandardConversion::Exact;
      s.to = derived->type.with(c.function->type->method_quals);
    }
}

std::string Overloading::describeArguments(const Cx &cx, std::span<const NodeId> args) {
  std::string s;
  for (NodeId a : args)
    s += (s.empty() ? "" : ", ") + u.print(shownType(cx, a));
  return "(" + s + ")";
}

Function *Overloading::resolve(const Cx &cx, std::span<Decl *const> found, NodeId object, std::span<const NodeId> args,
                               std::span<const TemplateArg> explicit_args, bool with_explicit, std::string_view name,
                               SourceLoc loc, QualType constructed, bool is_address) {
  SmallVector<Candidate> candidates;
  addCandidates(cx, found, object, args, explicit_args, with_explicit, candidates, is_address);
  if (cx.failed())
    return nullptr;
  const Decl *const first = found.empty() ? nullptr : targetOf(found[0]);
  const bool is_conversion =
      first && first->kind == DeclKind::Function && as<Function>(first)->function_kind == FunctionKind::Conversion;
  auto fail = [&](const char *for_constructor, const char *for_function, const char *behind) {
    const Notes notes = candidates.empty() ? explain(cx, found, object, args, explicit_args, with_explicit, is_address,
                                                     /*is_ambiguous=*/false)
                                           : explainTie(cx, candidates);
    cx.follow(loc,
              (constructed ? for_constructor + u.print(constructed)
                           : for_function + (is_conversion ? u.operators.nameOf(*first) : std::string(name))) +
                  behind + " (arguments: " + describeArguments(cx, args) + ")",
              {constructed ? Subject(constructed) : Subject(name)});
    u.addNotes(notes);
    return nullptr;
  };
  if (candidates.empty())
    return fail("no matching constructor for initialization of '", "no matching function for call to '", "'");
  bool is_ambiguous;
  const Candidate *best = bestCandidate(candidates, is_ambiguous);
  if (!best)
    return fail("call to constructor of '", "call to '", "' is ambiguous");
  return best->function;
}

//===----------------------------------------------------------------------===//
// Operators
//===----------------------------------------------------------------------===//

bool Overloading::operandTypes(const Cx &cx, NodeId e, bool with_explicit_bool, std::vector<QualType> &out) {
  const QualType type = cx.typeOf(e);
  auto add_type = [&](QualType t) {
    if (t->isReference())
      t = t.element();
    if (t->isArray())
      t = u.types.pointerTo(u.types.qualified(t.element(), t.quals()));
    if (t->isFunction())
      t = u.types.pointerTo(t);
    if (t->kind == TypeKind::Atomic)
      t = t.element();
    t = t.unqualified();
    if (std::none_of(out.begin(), out.end(), [&](QualType o) { return o->canonical == t->canonical; }))
      out.push_back(t);
  };
  if (type->kind == TypeKind::Overload) {
    // In "x == f", a conversion function template of x can convert to the type of f if f is not overloaded.
    if (const Function *f = onlyFunction(cx, e); f && (!f->parent || f->is_static_member))
      add_type(f->type);
    return true;
  }
  if (!type->isRecord())
    return add_type(type), false;
  if (!u.decls.complete(as<Class>(*type->record)))
    return false;
  // A generic lambda converts to pointers to functions.
  bool has_template = type->record->is_lambda && type->record->call_template && type->record->has_conversions;
  SmallVector<Decl *> functions;
  collectConversions(cx, *type->record, functions);
  for (Decl *d : functions)
    if (d->kind == DeclKind::Function) {
      auto *f = as<Function>(d);
      if ((!f->is_explicit || (with_explicit_bool && f->type.element()->isBool())) &&
          u.deduction.satisfiesConstraints(*f) && u.decls.result(as<Fn>(*f), cx, cx.locOf(e)))
        add_type(f->type.element());
    } else if (const QualType result = as<Template>(d)->function->type.element();
               !result->is_dependent && result->isArithmetic()) {
      if (Function *f = as<Template>(d)->function->is_explicit
                            ? nullptr
                            : u.deduction.conversion(cx, u.templates.templateOf(*d), e, result);
          f && !f->is_explicit && u.deduction.satisfiesConstraints(*f))
        add_type(result);
    } else {
      has_template |= !as<Template>(d)->function->is_explicit;
    }
  return has_template;
}

bool Overloading::beatsBuiltin(const Cx &cx, std::span<const NodeId> args, const Candidate &c) {
  if (!c.function || c.conversions.size() != args.size())
    return false;
  bool has_class = false;
  for (size_t i = 0; i != args.size(); ++i) {
    const Conversion &a = c.conversions[i];
    const bool is_class = cx.typeOf(args[i])->isRecord();
    has_class |= is_class;
    if (a.kind != Conversion::Standard ||
        (!is_class && (a.standard.rank != StandardConversion::Exact || !a.standard.from || !a.standard.to ||
                       !isSameUnqualified(a.standard.from, a.standard.to))))
      return false;
  }
  return has_class;
}

void Overloading::addBuiltinCandidates(const Cx &cx, Tok op, std::span<const NodeId> args,
                                       SmallVector<Candidate> &candidates) {
  const bool is_logical = op == Tok::AmpAmp || op == Tok::PipePipe || op == Tok::Exclaim;
  // Whether the operands convert to these types.
  auto add_candidate = [&](std::span<const QualType> params) {
    Candidate c;
    for (size_t i = 0; i != args.size(); ++i) {
      Conversion a;
      if (cx.typeOf(args[i])->isRecord()) {
        a = userConversion(cx, args[i], params[i], is_logical);
      } else if (params[i]->isReference()) {
        a = conversionTo(cx, args[i], params[i]);
      } else {
        a.standard = standardConversion(cx, args[i], params[i]);
        // [conv.bool]: only where a condition is wanted.
        if (const QualType from = cx.typeOf(args[i]); is_logical && from->kind == TypeKind::NullPtr)
          a.standard = {.rank = StandardConversion::Conversion, .from = from, .to = params[i]};
        a.kind = a.standard ? Conversion::Standard : Conversion::None;
      }
      if (!a)
        return false;
      c.conversions.push_back(a);
      c.builtin[i] = params[i];
    }
    for (const Candidate &o : candidates)
      if (!o.function && o.builtin[0]->canonical == c.builtin[0]->canonical &&
          (args.size() == 1 || o.builtin[1]->canonical == c.builtin[1]->canonical))
        return true;
    candidates.push_back(std::move(c));
    return true;
  };
  if (is_logical) {
    const QualType b[] = {u.types.get(TypeKind::Bool), u.types.get(TypeKind::Bool)};
    add_candidate(std::span(b).first(args.size()));
    return;
  }
  const bool is_assignment = isAssignment(op);
  const bool is_integral = op == Tok::Tilde || op == Tok::Percent || op == Tok::Amp || op == Tok::Pipe ||
                           op == Tok::Caret || op == Tok::LessLess || op == Tok::GreaterGreater ||
                           op == Tok::PercentEqual || op == Tok::AmpEqual || op == Tok::PipeEqual ||
                           op == Tok::CaretEqual || op == Tok::LessLessEqual || op == Tok::GreaterGreaterEqual;
  std::vector<QualType> a, b;
  const bool a_has_template = operandTypes(cx, args[0], false, a);
  const bool b_has_template = args.size() == 2 && operandTypes(cx, args[1], false, b);
  // There are operators for all pointers, and "template <class T> operator T *()" converts to each. const T * next to
  // the T * of a function that is no template is enough to make them ambiguous.
  auto add_pointer = [&](std::vector<QualType> &to) {
    const auto p = std::ranges::find_if(
        to, [](QualType t) { return t->isPointer() && !t.element()->isFunction() && !t.element().isConst(); });
    if (p != to.end())
      to.push_back(u.types.pointerTo(p->element().with(QualType::Const)));
  };
  if (a_has_template && cx.typeOf(args[0])->isRecord())
    add_pointer(a);
  if (b_has_template && cx.typeOf(args[1])->isRecord())
    add_pointer(b);
  // There are operators for all types of numbers. What a template converts to may be each of them, or the pointer that
  // the other operand is, and several conversions can be equally good for one.
  auto is_number = [](QualType t) { return t->isArithmetic(); };
  const bool has_numbers = std::ranges::any_of(a, is_number) || std::ranges::any_of(b, is_number);
  auto add_numbers = [&](size_t i, std::vector<QualType> &to, bool has_template, const std::vector<QualType> &other) {
    const bool is_changed = !i && (is_assignment || op == Tok::PlusPlus || op == Tok::MinusMinus);
    if (has_template)
      std::copy_if(other.begin(), other.end(), std::back_inserter(to), [&](QualType x) {
        return x->isPointerLike() || x->isMemberPointer() || (x->isEnum() && !is_changed);
      });
    // Next to a pointer there is only ptrdiff_t.
    if (has_template && !has_numbers && std::ranges::any_of(other, [](QualType x) { return x->isPointer(); }))
      to.push_back(u.types.get(TypeKind::Long));
    if (has_template ? !has_numbers
                     : (is_changed || !cx.typeOf(args[i])->isRecord() || std::ranges::count_if(to, is_number) < 2))
      return;
    for (TypeKind k : {TypeKind::Int, TypeKind::UInt, TypeKind::Long, TypeKind::ULong, TypeKind::LongLong,
                       TypeKind::ULongLong, TypeKind::Float, TypeKind::Double, TypeKind::LongDouble})
      if (const QualType type = u.types.get(k); !(is_integral && type->isFloat()))
        to.push_back(type);
  };
  // [over.built] has no operators that change enumerations.
  if (is_assignment || op == Tok::PlusPlus || op == Tok::MinusMinus)
    std::erase_if(a, [](QualType t) { return t->isEnum(); });
  const std::vector<QualType> a_types = a;
  add_numbers(0, a, a_has_template, b);
  if (args.size() == 2)
    add_numbers(1, b, b_has_template, a_types);
  auto promoted = [&](QualType t) {
    if (t->isEnum() && t->enumeration->is_scoped)
      return t;
    return t->isInteger() ? u.nodes.promotedType(cx, u.nodes.opaque(cx, t, 0)) : t;
  };
  // [over.built]: the operand that changes is a `VQ T &`. "=" does not convert to one.
  auto changed = [&](QualType x) {
    const QualType type = cx.typeOf(args[0]);
    if (type->kind == TypeKind::Atomic)
      return x;
    const unsigned quals = type->isRecord() ? 0 : topQuals(type) & ~QualType::Const;
    return u.types.referenceTo(x.with(quals), /*is_rvalue=*/false);
  };
  // A conversion function can also give a reference to a restrict pointer: int *__restrict &.
  auto add_pointer_operator = [&](QualType p[]) {
    if (add_candidate({p, args.size()}) || !p[0]->isReference() || !p[0].element()->isPointer())
      return;
    p[0] = u.types.referenceTo(p[0].element().with(QualType::Restrict), /*is_rvalue=*/false);
    add_candidate({p, args.size()});
  };
  if (op == Tok::Equal && cx.typeOf(args[0])->isRecord())
    return;
  // Whether there is such an operator for one operand of the type.
  auto has_unary = [&](QualType x) {
    const bool is_pointer = x->isPointer(), is_other = x->isPointerLike() || x->isMemberPointer();
    return op == Tok::Star    ? is_pointer && !x.element()->isVoid()
           : op == Tok::Tilde ? !is_other && !x->isFloat()
           : op == Tok::Minus ? !is_other
                              : is_pointer || !is_other;
  };
  if (args.size() == 1) {
    for (QualType x : a)
      if (!x->isRecord() && !(x->isEnum() && x->enumeration->is_scoped) && has_unary(x)) {
        QualType p[] = {op == Tok::PlusPlus || op == Tok::MinusMinus ? changed(x) : promoted(x)};
        add_pointer_operator(p);
      }
    return;
  }
  const bool is_equality = op == Tok::EqualEqual || op == Tok::ExclaimEqual;
  // "?:" gives what both become, as a comparison compares it.
  const bool is_comparison = is_equality || op == Tok::Question || op == Tok::Less || op == Tok::Greater ||
                             op == Tok::LessEqual || op == Tok::GreaterEqual || op == Tok::Spaceship;
  // Only pointers to objects are for arithmetic.
  auto is_operand = [&](NodeId e, QualType t) {
    if (is_comparison || op == Tok::ArrowStar)
      return true;
    if (t->isPointer())
      return !t.element()->isVoid() && !t.element()->isFunction();
    return !cx.typeOf(e)->isRecord() || t->isArithmetic() || t->isVector();
  };
  for (QualType x : a)
    for (QualType y : b) {
      if (x->isRecord() || y->isRecord() || !is_operand(args[0], x) || !is_operand(args[1], y))
        continue;
      auto is_unordered = [](QualType t) {
        return t->isMemberPointer() || (t->isPointer() && t.element()->isFunction());
      };
      if (op == Tok::Spaceship && (is_unordered(x) || is_unordered(y)))
        continue;
      if (x->isArithmetic() && y->isArithmetic()) {
        const bool has_scoped =
            (x->isEnum() && x->enumeration->is_scoped) || (y->isEnum() && y->enumeration->is_scoped);
        if (op == Tok::LBracket || !has_numbers || (is_integral && (x->isFloat() || y->isFloat())) ||
            (has_scoped && (!is_comparison || x->canonical != y->canonical)))
          continue;
        const QualType p[] = {is_assignment ? changed(x) : promoted(x), promoted(y)}, same[] = {x, y};
        if (is_comparison && x->isEnum() && x->canonical == y->canonical && (has_scoped || op != Tok::Question))
          add_candidate(same);
        add_candidate(p);
      } else if (x->isPointerLike() || y->isPointerLike() || x->isMemberPointer() || y->isMemberPointer()) {
        const bool px = x->isPointerLike() || x->isMemberPointer(), py = y->isPointerLike() || y->isMemberPointer();
        if (px && py) {
          // Operators for two pointers exist only if both convert to one pointer type.
          const QualType first[] = {x, x}, second[] = {y, y}, own[] = {x, y};
          if (op == Tok::Minus) {
            // The operands keep their own types: builtinBinary refuses `Derived *` - `Base *`.
            if (const QualType common = u.operators.commonPointer(x, y)) {
              const QualType both[] = {common, common};
              add_candidate(isSameUnqualified(x.element(), y.element()) ? both : own);
            }
          } else if (op == Tok::ArrowStar) {
            if (x->isPointer() && y->isMemberPointer() &&
                (isSameUnqualified(y->params[0], x.element()) || isBaseOf(y->params[0], x.element())))
              add_candidate(own);
          } else if (is_comparison) {
            // Null pointers are only equal, not ordered.
            const bool is_ordered = !is_equality && op != Tok::Question;
            auto add_same = [&](std::span<const QualType> types) {
              return !(is_ordered && types[0]->kind == TypeKind::NullPtr) && add_candidate(types);
            };
            if (add_same(first) || add_same(second))
              continue;
            if (const QualType common = u.operators.commonPointer(x, y)) {
              const QualType both[] = {common, common};
              add_candidate(both);
            }
          }
        } else if (((px ? x : y)->isPointer() &&
                    (op == Tok::Plus || op == Tok::LBracket ||
                     (px && (op == Tok::Minus || op == Tok::PlusEqual || op == Tok::MinusEqual)))) ||
                   (is_comparison &&
                    (px ? u.nodes.isNullConstant(cx, args[1]) : u.nodes.isNullConstant(cx, args[0])))) {
          const QualType index = u.types.get(TypeKind::Long);
          QualType p[] = {px              ? (is_assignment ? changed(x) : x)
                          : is_comparison ? y
                                          : index,
                          py              ? y
                          : is_comparison ? x
                                          : index};
          add_pointer_operator(p);
        }
      } else if (op != Tok::LBracket && (x->isVector() || y->isVector())) {
        const QualType p[] = {x, y};
        add_candidate(p);
      }
    }
}

void Overloading::evaluateFromRight(const Cx &cx, NodeId e) {
  if (e != Bad && cx.node(e).is(NodeKind::Deref))
    e = cx.node(e).a;
  if (e != Bad && cx.node(e).is(NodeKind::Call))
    cx.node(e).extra = 1;
}

bool Overloading::isAssignment(Tok op) {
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

// Returns false after an error: `found`, the operators `name` of the base `owner`, are not all static, and `c` has
// several subobjects of that base.
bool Overloading::checkSubobject(const Cx &cx, const Record &c, const Record *owner, std::span<Decl *const> found,
                                 const std::string &name, SourceLoc loc) {
  SmallVector<uint32_t> path;
  if (!owner || owner == &c ||
      std::ranges::all_of(found,
                          [](Decl *d) {
                            const auto *f =
                                targetOf(d)->kind == DeclKind::Function ? as<Function>(targetOf(d)) : nullptr;
                            return f && f->is_static_member && !f->hasExplicitObject();
                          }) ||
      findBasePath(c, *owner, path) < 2)
    return true;
  cx.fail(loc, "non-static member '" + name + "' found in multiple base-class subobjects of type '" +
                   u.print(owner->type) + "'");
  return false;
}

// Returns the class with using-declarations for some of the members, or null.
const Record *Overloading::collectOperators(const Cx &cx, Tok op, NodeId object, std::span<const NodeId> args,
                                            bool is_member_only, SmallVector<Decl *> &members,
                                            SmallVector<Decl *> &others) {
  const Record *named_in = nullptr;
  std::string text = op == Tok::LParen     ? "operator()"
                     : op == Tok::LBracket ? "operator[]"
                     : op == Tok::CoAwait  ? "operator co_await"
                                           : std::string("operator") + spelling(op);
  const Identifier *name = u.lookup.special(text);
  if (cx.typeOf(object)->isRecord()) {
    SmallVector<Decl *> found;
    Class &c = as<Class>(*cx.typeOf(object)->record);
    Class *owner = nullptr;
    // [over.match.oper]/3: a complete class or one that is being defined.
    if ((u.decls.complete(c) || c.is_being_defined) &&
        u.lookup.findMembers(cx, c, name, found, cx.locOf(object), &owner)) {
      if (!checkSubobject(cx, c, owner, found, text, cx.locOf(object)))
        return nullptr;
      collectOverloads(found, members);
    }
    for (const Decl *d : found)
      if (targetOf(const_cast<Decl *>(d)) != d && d->scope && d->scope->kind == DeclScope::Class)
        named_in = as<Record>(d->scope->owner);
  }
  if (is_member_only || cx.failed())
    return named_in;
  // Members of the class around the expression are not found.
  SmallVector<Decl *> found;
  findOperators(cx, name, found);
  if (cx.operators && cx.operators->has_known_operands)
    u.lookup.byArguments(cx, name, args, cx.operators->order, found);
  else
    u.lookup.byArguments(cx, name, args, found);
  collectOverloads(found, others);
  return named_in;
}

void Overloading::findOperators(const Cx &cx, const Identifier *name, SmallVector<Decl *> &out) {
  const Scope *s = nullptr;
  if (const Fn *f = cx.function(); f && f->tree)
    s = f->tree->scope;
  else if (cx.access_class && as<Class>(cx.access_class)->tree)
    s = as<Class>(cx.access_class)->tree->scope;
  else if (const Decl *v = cx.initialized_variable; v && v->kind == DeclKind::Variable && as<Var>(v)->tree)
    s = as<Var>(v)->tree->scope;
  uint32_t order = cx.order;
  std::vector<const Scope *> visited, nominated;
  if (cx.operators) {
    s = cx.operators->from, order = cx.operators->order;
    for (; s && s->kind != Scope::Namespace && out.empty(); s = s->parent) {
      Symbol *newest = s->kind == Scope::Block ? s->find(name) : nullptr;
      while (newest && newest->order > order)
        newest = newest->prev;
      if (newest)
        u.lookup.add(cx, newest, nullptr, out);
      for (const Nominated &n : s->nominated())
        if (n.order <= order)
          nominated.push_back(n.scope);
    }
    if (!out.empty())
      return;
  }
  while (s && s->kind != Scope::Namespace)
    s = s->parent;
  auto find = [&](auto &self, const Scope &in) -> void {
    if (std::ranges::find(visited, &in) != visited.end())
      return;
    visited.push_back(&in);
    Symbol *newest = in.find(name);
    while (newest && newest->order > order)
      newest = newest->prev;
    if (newest)
      u.lookup.add(cx, newest, nullptr, out);
    for (const Nominated &n : in.nominated())
      if (!n.order)
        self(self, *n.scope);
      else if (n.order <= order)
        nominated.push_back(n.scope);
  };
  auto encloses = [&](const Scope *inner) {
    while (inner && inner != s)
      inner = inner->parent;
    return inner == s;
  };
  // What a using-directive names shows in the innermost namespace around both.
  for (s = s ? s : &u.global; s && out.empty(); s = s->parent) {
    find(find, *s);
    for (size_t i = 0; i != nominated.size(); ++i)
      if (const Scope &other = *nominated[i]; encloses(&other))
        find(find, other);
  }
}

bool Overloading::convertOperands(const Cx &cx, Tok op, std::span<NodeId> args, const Candidate &c, SourceLoc loc) {
  for (size_t i = 0; i != args.size(); ++i) {
    // <=> does not take a bool that is promoted, nor a number that gets narrower.
    QualType to = c.builtin[i];
    if (const QualType given =
            op == Tok::Spaceship && c.conversions[i].function ? c.conversions[i].function->type.element() : QualType();
        given && (given->isReference() ? given.element() : given)->isArithmetic())
      to = (given->isReference() ? given.element() : given).unqualified();
    if (cx.typeOf(args[i])->isRecord())
      args[i] = u.init.convertByFunction(cx, args[i], c.conversions[i], to, loc);
    else if (cx.node(args[i]).is(NodeKind::OverloadSet))
      args[i] = u.init.applyStandard(cx, args[i], c.builtin[i], loc);
    if (args[i] == Bad)
      return false;
  }
  return true;
}

bool Overloading::convertConditional(const Cx &cx, NodeId &a, NodeId &b, SourceLoc loc) {
  NodeId args[] = {a, b};
  SmallVector<Candidate> candidates;
  addBuiltinCandidates(cx, Tok::Question, args, candidates);
  bool is_ambiguous;
  const Candidate *const best = cx.failed() ? nullptr : bestCandidate(candidates, is_ambiguous);
  if (!best || std::ranges::any_of(best->conversions, &Conversion::is_ambiguous) ||
      !convertOperands(cx, Tok::Question, args, *best, loc))
    return false;
  a = args[0], b = args[1];
  return true;
}

NodeId Overloading::overloadedOperator(const Cx &cx, Tok op, std::span<NodeId> args, SourceLoc loc, bool is_postfix,
                                       bool may_rewrite, bool *uses_other) {
  if (std::ranges::find(args, Bad) != args.end())
    return Bad;
  auto is_overloadable = [&](NodeId e) { return cx.typeOf(e)->isRecord() || cx.typeOf(e)->isEnum(); };
  if (!is_overloadable(args[0]) && (args.size() == 1 || !is_overloadable(args[1])))
    return NodeId::None;
  // The address of an object needs no complete class.
  for (NodeId &a : args)
    if (cx.typeOf(a)->isRecord() && !u.decls.complete(as<Class>(*cx.typeOf(a)->record)) && op == Tok::Amp &&
        args.size() == 1)
      return NodeId::None;
  const bool is_member_only = op == Tok::Equal || op == Tok::LBracket || op == Tok::LParen || op == Tok::Arrow;
  SmallVector<Decl *> members, others;
  const Record *named_in = collectOperators(cx, op, args[0], args, is_member_only, members, others);
  SmallVector<NodeId> operands(args.begin(), args.end());
  if (is_postfix)
    operands.push_back(u.nodes.literal(cx, 0, u.types.intType(), loc));
  SmallVector<Candidate> candidates;
  const std::span<const NodeId> all(operands);
  // Reads `named_in`, which each call of collectOperators sets for its members.
  auto add_members = [&](std::span<Decl *const> list, NodeId object, std::span<const NodeId> values) {
    const size_t first = candidates.size();
    addCandidates(cx, list, object, values, {}, false, candidates);
    if (named_in)
      countAsMembers(cx, std::span(candidates.data(), candidates.size()).subspan(first), object, named_in);
  };
  add_members(members, operands[0], all.subspan(1));
  auto add_others = [&](std::span<Decl *const> list, std::span<const NodeId> values) {
    const size_t first = candidates.size();
    addCandidates(cx, list, NodeId::None, values, {}, false, candidates);
    // [over.match.oper]/3: without operands of classes it needs a parameter of the enumeration.
    if (std::ranges::any_of(values, [&](NodeId e) { return cx.typeOf(e)->isRecord(); }))
      return;
    auto has_enum = [&](const Candidate &c) {
      const std::span<const QualType> params = c.function->type->params;
      for (size_t i = 0; i != std::min(params.size(), values.size()); ++i)
        if (cx.typeOf(values[i])->isEnum() &&
            isSameUnqualified(params[i]->isReference() ? params[i].element() : params[i], cx.typeOf(values[i])))
          return true;
      return false;
    };
    candidates.erase(std::remove_if(candidates.begin() + first, candidates.end(), std::not_fn(has_enum)),
                     candidates.end());
  };
  add_others(others, all);
  const bool is_cxx20 = u.since(LangOptions::CXX20);
  const bool is_relational = op == Tok::Less || op == Tok::Greater || op == Tok::LessEqual || op == Tok::GreaterEqual;
  Tok base = op;
  // Operators `base` if that is not `op`.
  SmallVector<Decl *> base_members, base_others;
  if (is_cxx20 && may_rewrite && args.size() == 2 && !cx.failed()) {
    base = op == Tok::ExclaimEqual ? Tok::EqualEqual : is_relational ? Tok::Spaceship : op;
    if (base == Tok::EqualEqual || base == Tok::Spaceship) {
      const NodeId reversed[] = {args[1], args[0]};
      SmallVector<Decl *> rm, ro;
      size_t first = candidates.size();
      if (base != op) {
        named_in = collectOperators(cx, base, args[0], args, false, base_members, base_others);
        add_members(base_members, args[0], all.subspan(1));
        add_others(base_others, all);
      }
      for (size_t i = first; i != candidates.size(); ++i)
        candidates[i].is_rewritten = true;
      first = candidates.size();
      named_in = collectOperators(cx, base, args[1], reversed, false, rm, ro);
      if (base == Tok::EqualEqual) {
        // An == with a corresponding != is not reversed.
        for (SmallVector<Decl *> *found : {&rm, &ro})
          erase_if(*found, [&](Decl *d) { return hasMatchingNotEqual(cx, d, args[1]); });
      }
      add_members(rm, args[1], std::span(reversed).subspan(1));
      add_others(ro, reversed);
      for (size_t i = first; i != candidates.size(); ++i) {
        candidates[i].is_rewritten = candidates[i].is_reversed = true;
        std::swap(candidates[i].conversions[0], candidates[i].conversions[1]);
      }
    }
  }
  // [class.compare.default]: the comparison whose body is made is no candidate.
  const Fn *const own = cx.state ? cx.state->function : nullptr;
  const bool is_in_defaulted = own && own->is_defaulted;
  if (is_in_defaulted)
    erase_if(candidates, [&](const Candidate &c) { return &as<Fn>(c.function)->entity() == &own->entity(); });
  if (cx.failed())
    return Bad;
  const bool has_builtin = op != Tok::LParen && op != Tok::CoAwait && op != Tok::Arrow && op != Tok::Comma &&
                           op != Tok::Amp && !(op == Tok::Equal && cx.typeOf(args[0])->isRecord());
  // `double &` of the built-in operator can be better than the `const T &` of another candidate.
  const bool changes_scalar = isAssignment(op) && !cx.typeOf(args[0])->isRecord();
  if ((has_builtin || (op == Tok::Amp && args.size() == 2)) &&
      (changes_scalar ||
       std::ranges::none_of(candidates, [&](const Candidate &c) { return beatsBuiltin(cx, args, c); })))
    addBuiltinCandidates(cx, op, args, candidates);
  if (cx.failed())
    return Bad;
  if (candidates.empty()) {
    if (op == Tok::Comma || op == Tok::CoAwait || (op == Tok::Amp && args.size() == 1))
      return NodeId::None;
    if (!cx.typeOf(args[0])->isRecord() && (args.size() == 1 || !cx.typeOf(args[1])->isRecord()))
      return NodeId::None;
    if (op == Tok::ArrowStar)
      return NodeId::None;
    auto type_of = [&](size_t i) { return "'" + u.print(cx.typeOf(args[i])) + "'"; };
    Notes notes;
    auto explain_both = [&](std::span<Decl *const> in_class, std::span<Decl *const> outside) {
      for (const bool is_member : {true, false}) {
        const Notes more = explain(cx, is_member ? in_class : outside, is_member ? operands[0] : NodeId::None,
                                   all.subspan(is_member), {}, /*with_explicit=*/false, /*is_address=*/false,
                                   /*is_ambiguous=*/false);
        notes.insert(notes.end(), more.begin(), more.end());
      }
    };
    explain_both(members, others), explain_both(base_members, base_others);
    cx.fail(loc, op == Tok::LBracket ? "type " + type_of(0) + " does not provide a subscript operator"
                 : op == Tok::PlusPlus || op == Tok::MinusMinus
                     ? std::string("cannot ") + (op == Tok::PlusPlus ? "increment" : "decrement") + " value of type " +
                           type_of(0)
                 : args.size() == 1
                     ? "invalid argument type " + type_of(0) + " to unary expression"
                     : "invalid operands to binary expression (" + type_of(0) + " and " + type_of(1) + ")");
    return u.addNotes(notes), Bad;
  }
  bool is_ambiguous;
  const Candidate *best = bestCandidate(candidates, is_ambiguous);
  // An operator that is ambiguous with its reversed form does not satisfy a constraint, and a defaulted comparison that
  // needs it is deleted.
  if (best && !best->is_reversed && (is_in_defaulted || cx.rejectsExtensions()) &&
      std::ranges::any_of(candidates, [&](const Candidate &c) {
        return areReversed(c, *best) && (compareConversions(c.conversions[0], best->conversions[0]) > 0 ||
                                         compareConversions(c.conversions[1], best->conversions[1]) > 0);
      }))
    best = nullptr;
  if (!best || (!best->function && std::ranges::any_of(best->conversions, &Conversion::is_ambiguous))) {
    const Notes notes = explainTie(cx, candidates, spelling(op), loc);
    cx.fail(loc, std::string("use of overloaded operator '") + spelling(op) + "' is ambiguous with operands " +
                     describeArguments(cx, args));
    return u.addNotes(notes), Bad;
  }
  // What the class gives is not converted again, so a null pointer does not become one to an object.
  if (!best->function && (is_relational || op == Tok::Spaceship || op == Tok::Star || op == Tok::Plus ||
                          op == Tok::Minus || op == Tok::LBracket))
    for (const Conversion &c : best->conversions)
      if (c.function && c.function->type.element()->kind == TypeKind::NullPtr)
        return cx.fail(loc, std::string("invalid operand of type '") + u.print(c.function->type.element()) + "' for '" +
                                spelling(op) + "'");
  if (!best->function && args.size() == 2)
    for (int i = 0; i != 2; ++i) {
      // Nor does a floating-point number become an index.
      QualType pointer = best->builtin[!i];
      if (pointer->isReference())
        pointer = pointer.element();
      const Function *const f = best->conversions[i].function;
      if (!f || !pointer->isPointer() || !best->builtin[i]->isArithmetic())
        continue;
      const QualType given = f->type.element();
      if (!(given->isReference() ? given.element() : given)->isInteger())
        return cx.fail(loc, op == Tok::LBracket
                                ? "array subscript is not an integer"
                                : "invalid operands to binary expression ('" + u.print(cx.typeOf(args[0])) + "' and '" +
                                      u.print(cx.typeOf(args[1])) + "')");
    }
  if (!best->function)
    return convertOperands(cx, op, args, *best, loc) ? NodeId::None : Bad;
  Function &f = *best->function;
  if (best->is_reversed)
    std::swap(operands[0], operands[1]);
  NodeId result;
  if (f.parent && !f.hasExplicitObject())
    result = u.operators.callMember(cx, f, operands[0], std::span(operands).subspan(1), loc);
  else
    result = u.operators.buildCall(cx, f, NodeId::None, operands, loc);
  if (result == Bad)
    return Bad;
  // [over.match.oper]/10 requires bool. Other integers are an extension, as in clang, but not in a constraint.
  if (const QualType type = f.type.element(); best->is_rewritten && base == Tok::EqualEqual && !type->isBool() &&
                                              (!type->isInteger() || cx.rejectsExtensions()))
    return cx.fail(loc, "return type '" + u.print(type) + "' of selected 'operator==' function for rewritten '" +
                            spelling(op) + "' comparison is not 'bool'");
  if (args.size() == 2 && isAssignment(op))
    evaluateFromRight(cx, result);
  if (!best->is_rewritten || base == op)
    return best->is_reversed && op == Tok::Spaceship
               ? u.operators.binaryOperator(cx, Tok::Spaceship, u.nodes.literal(cx, 0, u.types.intType(), loc), result,
                                            loc, /*may_rewrite=*/false)
               : result;
  if (uses_other)
    *uses_other = true;
  if (op == Tok::ExclaimEqual)
    return u.operators.unaryCXX(cx, Tok::Exclaim, result, loc);
  // x < y is (x <=> y) < 0 or 0 < (y <=> x).
  const NodeId zero = u.nodes.literal(cx, 0, u.types.intType(), loc);
  return best->is_reversed ? u.operators.binaryOperator(cx, op, zero, result, loc, /*may_rewrite=*/false)
                           : u.operators.binaryOperator(cx, op, result, zero, loc, /*may_rewrite=*/false);
}

bool Overloading::hasMatchingNotEqual(const Cx &cx, Decl *equal, NodeId object) {
  const Function *f = signatureOf(*equal);
  if (!f)
    return false;
  const Identifier *const name = u.lookup.special("operator!=");
  SmallVector<Decl *> found;
  if (f->parent) {
    // The operator of a base is found in the class of the operand, whose own operator!= hides that of the base.
    Attempt attempt(cx);
    u.lookup.findMembers(attempt.cx, as<Class>(*cx.typeOf(object)->record), name, found, cx.locOf(object));
  } else {
    const DeclTree *tree =
        equal->kind == DeclKind::Template ? static_cast<const DeclTree *>(as<Tmpl>(equal)->tree) : as<Fn>(f)->tree;
    if (Symbol *newest = tree && tree->symbol && tree->symbol->scope ? tree->symbol->scope->find(name) : nullptr)
      u.lookup.add(cx, newest, nullptr, found, /*with_hidden=*/true);
  }
  return std::ranges::any_of(found, [&](Decl *d) {
    d = targetOf(d);
    const Function *g = isFunctionLike(d) && d->kind == equal->kind ? signatureOf(*d) : nullptr;
    return g && std::ranges::equal(g->type->canonical->params, f->type->canonical->params) &&
           (d->kind != DeclKind::Template || u.templates.isSameParams(*as<Tmpl>(equal), *as<Tmpl>(d)));
  });
}
} // namespace lamvil::front
