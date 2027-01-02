//===- Classes.cpp - Complete classes and their implicit members ----------===//
#include "Front/References.h"
#include "Front/Unit.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Properties of functions and types
//===----------------------------------------------------------------------===//

bool Classes::isTopConst(QualType t) {
  while (t->isArray() && !t.isConst())
    t = t.element();
  return t.isConst();
}

static bool isTopVolatile(QualType t) {
  while (t->isArray() && !t.isVolatile())
    t = t.element();
  return t.isVolatile();
}

bool Classes::hasInitializer(const Field &f) {
  const VariableTree *tree = as<FieldDecl>(f).tree;
  return tree && tree->style != InitStyle::None;
}

// What the declarator says, or null.
static const FunctionTypeTree *declaratorOf(const Function &f) {
  const FunctionTree *tree = as<Fn>(f).tree;
  const TypeTree *t = tree ? tree->type : nullptr;
  while (t && t->kind != TypeTreeKind::Function)
    t = t->element;
  return t ? t->function : nullptr;
}

bool Classes::isConstrained(const Function &f) {
  const FunctionTypeTree *t = declaratorOf(f);
  return t && t->requires_clause;
}

bool Classes::hasOpenNoexcept(const Function &f) {
  if (f.inherited() || f.is_implicit || f.is_exception_known || f.type.isNoexcept())
    return false;
  const FunctionTypeTree *t = declaratorOf(f);
  return t && t->noexcept_value;
}

bool Classes::isInTemplate(const Function &f) {
  if (f.instance && f.instance->is_explicit_specialization)
    return false;
  if (f.instance || f.parent)
    return f.instance || isInTemplate(*f.parent);
  // A friend that is defined in a class.
  for (const Env *e = as<Fn>(f).env; e; e = e->outer)
    if (e->kind == Env::OfClass)
      return isInTemplate(*e->cls);
  return false;
}

bool Classes::isInTemplate(const Record &r) {
  if (r.instance && r.instance->is_explicit_specialization)
    return false;
  if (r.instance || r.member_of)
    return true;
  if (r.function)
    return isInTemplate(*r.function);
  for (const DeclScope *s = r.scope; s; s = s->parent)
    if (s->kind == DeclScope::Class)
      return isInTemplate(*as<Record>(s->owner));
  return false;
}

bool Classes::isInternalScope(const DeclScope *s) {
  for (; s; s = s->parent)
    if (s->kind == DeclScope::Namespace && s->owner && as<NamespaceDecl>(s->owner)->is_internal)
      return true;
  return false;
}

bool Classes::checkConcrete(const Cx &cx, QualType type, SourceLoc loc, const char *what) {
  type = elementOf(type);
  if (!type->isRecord() || !type->record->is_abstract || type->record == cx.initialized_base)
    return true;
  return cx.failTo(loc, what ? std::string(what) + " type '" + u.print(type) + "' is an abstract class"
                             : "allocating an object of abstract class type '" + u.print(type) + "'");
}

//===----------------------------------------------------------------------===//
// Special members
//===----------------------------------------------------------------------===//

// The members of the class itself.
static Lookup::Found membersOf(Unit &u, const Record &r, const Identifier *name) {
  Lookup::Found found;
  auto &c = const_cast<Class &>(as<Class>(r));
  if (name == u.lookup.id_ctor)
    u.lookup.constructorsOf(c, found);
  else
    u.lookup.ownMembers(c, name, found);
  return found;
}

// The offsets of the fields of `c`, which has its layout, for an index.
static void noteOffsets(Unit &u, const Record &c) {
  if (u.references)
    for (const Field *f : c.fields)
      if (const VariableTree *const tree = static_cast<const FieldDecl *>(f)->tree)
        u.references->noteValue(*tree, f->bit_offset);
}

// The same without templates, and without functions of bases that a using-declaration names.
static SmallVector<Function *> functionsOf(Unit &u, const Record &r, const Identifier *name) {
  SmallVector<Function *> functions;
  for (Decl *d : membersOf(u, r, name))
    // One with an error is no member that the class has typed.
    if (d->kind == DeclKind::Function && as<Function>(d)->parent == &r && u.decls.typed(as<Fn>(*d)))
      functions.push_back(as<Function>(d));
  return functions;
}

// Calls `fn` for the class of each base and field, with the field or null and whether a const object can change it.
// An assignment does not go to virtual bases of the bases.
template <class F> static void visitSubobjects(const Record &r, SpecialMember kind, F fn) {
  // The virtual bases of an abstract class are left to the classes derived from it.
  const bool has_virtual = !r.is_abstract || assigns(kind);
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual || has_virtual)
      fn(*b.record, nullptr, false, b.is_virtual);
  for (const VirtualBase &b : r.virtual_bases)
    if (!assigns(kind) && has_virtual &&
        std::ranges::none_of(r.bases, [&](const BaseClass &d) { return d.is_virtual && d.record == b.record; }))
      fn(*b.record, nullptr, false, true);
  for (const Field *f : r.fields)
    if (QualType type = elementOf(f->type); type->isRecord())
      fn(*type->record, f, f->is_mutable, false);
}

// Copy and move constructors and assignments, the default constructor and the destructor.
SpecialMember Classes::specialMember(const Function &f) {
  if (!f.parent || (f.is_static_member && !f.hasExplicitObject()) || (f.instance && f.instance->from))
    return SpecialMember::None;
  if (f.function_kind == FunctionKind::Destructor)
    return SpecialMember::Destructor;
  const std::span<const QualType> params = std::span(f.type->params).subspan(sourceIndex(f));
  auto refers_to_own = [&](QualType p) {
    return p->isReference() && p.element()->isRecord() && p.element()->record == f.parent;
  };
  if (f.function_kind == FunctionKind::Constructor) {
    if (!f.num_required && (params.empty() || !refers_to_own(params[0])))
      return SpecialMember::DefaultConstructor;
    if (!params.empty() && f.num_required <= 1 && refers_to_own(params[0]))
      return params[0]->isLValueReference() ? SpecialMember::CopyConstructor : SpecialMember::MoveConstructor;
    return SpecialMember::None;
  }
  if (f.function_kind == FunctionKind::Operator && f.op == Tok::Equal && params.size() == 1) {
    if (refers_to_own(params[0]))
      return params[0]->isLValueReference() ? SpecialMember::CopyAssignment : SpecialMember::MoveAssignment;
    if (params[0]->isRecord() && params[0]->record == f.parent)
      return SpecialMember::CopyAssignment;
  }
  return SpecialMember::None;
}

void Classes::setResultType(Unit &u, Function &f, QualType result) {
  f.type = u.types.functionLike(f.type, result, f.type->params);
}

static void setNoexcept(Unit &u, Function &f, bool is_noexcept) {
  f.type = u.types.method(f.type, f.type->method_quals, f.type->ref_qualifier, is_noexcept);
}

// Record::loc is that of the first declaration.
static SourceLoc placeOfDefinition(Unit &u, const Record &r) {
  const ClassTree *const tree = as<Class>(r).tree ? as<Class>(r).tree->definition : nullptr;
  return tree ? u.tokens[tree->base + tree->extent.at].loc : r.loc;
}

// For the constructors of a class that has a part of the class `r`.
static bool hasUsableDestructor(const Record &r) {
  return r.destructor && !r.destructor->is_deleted && r.destructor->access == Access::Public;
}

static bool hasPlain(const Record &r, SpecialMember kind) { return as<Class>(r).plain_members & bitOf(kind); }

bool Classes::copiesNonConstOnly(const Record &r, SpecialMember kind) {
  bool has_copy = false;
  for (const Function *f : functionsOf(u, r, assigns(kind) ? u.lookup.id_assign : u.lookup.id_ctor)) {
    if (f->special != kind || f->is_hidden || !u.deduction.satisfiesConstraints(*f))
      continue;
    const QualType p = sourceType(*f);
    if (!p->isReference() || p.element().isConst())
      return false;
    has_copy = true;
  }
  return has_copy;
}

// The function of a class that copies or creates an object as `kind` says, without a full resolution.
// `on_const`: what is assigned to is const.
const Function *Classes::selectSpecial(const Cx &cx, const Record &r, SpecialMember kind, bool is_const,
                                       bool on_const) {
  if (kind == SpecialMember::Destructor)
    return r.destructor;
  const bool is_assignment = assigns(kind);
  const bool is_move = kind == SpecialMember::MoveConstructor || kind == SpecialMember::MoveAssignment;
  const Function *copy = nullptr, *exact = nullptr;
  bool is_ambiguous = false;
  unsigned num_defaults = 0;
  auto quals_of = [](const Function &f) {
    const QualType p = sourceType(f);
    return p->isReference() ? p.element().quals() : 0;
  };
  for (const Function *f : functionsOf(u, r, is_assignment ? u.lookup.id_assign : u.lookup.id_ctor)) {
    // A base or member that is assigned to is an lvalue, for which operator=() && is no candidate.
    if (f->is_hidden || bool(f->type->method_quals & QualType::Const) != on_const || f->type->ref_qualifier == 2 ||
        !u.deduction.satisfiesConstraints(*f))
      continue;
    num_defaults += kind == SpecialMember::DefaultConstructor && !f->inherited() && !f->num_required;
    // A(const A & = a) is a default constructor, too.
    if (kind == SpecialMember::DefaultConstructor && f->special != kind && !f->inherited() &&
        !f->type->params.empty() && !f->num_required) {
      copy = f;
      continue;
    }
    // Constraints make a function the better one.
    if (f->special == kind && kind != SpecialMember::CopyConstructor && kind != SpecialMember::CopyAssignment) {
      if (is_const && !(quals_of(*f) & QualType::Const))
        continue;
      if (!exact || exact->inherited() || (isConstrained(*f) && !f->inherited()))
        exact = f;
      continue;
    }
    const bool is_copy = f->special == (is_assignment ? SpecialMember::CopyAssignment : SpecialMember::CopyConstructor);
    if (kind == SpecialMember::DefaultConstructor || !is_copy)
      continue;
    const QualType p = sourceType(*f);
    const bool takes_const = !p->isReference() || p.element().isConst();
    if (((is_const || is_move) && !takes_const) || (is_move && p->isReference() && p.element().isVolatile()))
      continue;
    // The one with fewer qualifiers is better.
    const unsigned own = quals_of(*f), other = copy ? quals_of(*copy) : own;
    const bool is_better = !copy || isConstrained(*f) || (own != other && !(own & ~other));
    is_ambiguous = !is_better && (other & ~own);
    if (is_better)
      copy = f;
  }
  if (is_assignment && !on_const && !exact && !copy)
    return selectSpecial(cx, r, kind, is_const, true);
  // An inherited one can be as good as another one: A(); A(int = 1);
  if (kind == SpecialMember::DefaultConstructor && (!exact || exact->inherited() || num_defaults > 1)) {
    // A template with default arguments makes default constructors too, but none that copies.
    const Lookup::Found all = membersOf(u, r, u.lookup.id_ctor);
    SmallVector<Candidate> candidates;
    if (!cx.failed() && (exact || num_defaults > 1 ||
                         std::ranges::any_of(all, [](const Decl *d) { return d->kind == DeclKind::Template; })))
      u.overloading.addCandidates(cx, all, NodeId::None, {}, {}, /*with_explicit=*/true, candidates);
    if (!candidates.empty()) {
      const Candidate *const best = u.overloading.bestCandidate(candidates, is_ambiguous);
      return best ? best->function : nullptr;
    }
  }
  // For an xvalue, operator=(A) and operator=(A &&) are both exact matches ([over.ics.rank]).
  if (kind == SpecialMember::MoveAssignment && exact &&
      std::ranges::any_of(functionsOf(u, r, u.lookup.id_assign), [&](const Function *f) {
        return f->special == SpecialMember::CopyAssignment && !f->is_hidden && f->type->ref_qualifier != 2 &&
               !sourceType(*f)->isReference() && u.deduction.satisfiesConstraints(*f);
      }))
    return nullptr;
  // A(T &), A(B<U> &&) and the like can fit better than what is const, and than A(A &) for a move.
  const Function *const best = exact ? exact : is_ambiguous ? nullptr : copy;
  // One can also be the only candidate, where no operator=(const A &) is viable. It beats a copy that adds qualifiers
  // to those of the source, as A(const volatile A &) does to a const source.
  const unsigned source = is_const ? unsigned(QualType::Const) : 0;
  if (kind != SpecialMember::DefaultConstructor &&
      (exact ? quals_of(*exact) : is_move || (!best && !is_ambiguous) || (best && quals_of(*copy) != source))) {
    Lookup::Found all = membersOf(u, r, is_assignment ? u.lookup.id_assign : u.lookup.id_ctor);
    erase_if(all, [](const Decl *d) { return d->kind == DeclKind::Function && as<Function>(d)->is_hidden; });
    if (std::ranges::any_of(all, [](const Decl *d) { return d->kind != DeclKind::Function; })) {
      Attempt attempt(cx);
      const QualType type = is_const ? r.type.with(QualType::Const) : r.type;
      const NodeId other = u.traits.valueOfType(attempt.cx, u.types.referenceTo(type, is_move), 0);
      const NodeId object =
          is_assignment ? u.traits.valueOfType(attempt.cx, u.types.referenceTo(r.type, false), 0) : NodeId::None;
      SmallVector<Candidate> candidates;
      u.overloading.addCandidates(attempt.cx, all, object, {&other, 1}, {}, /*with_explicit=*/true, candidates);
      bool has_equal;
      if (const Candidate *c = candidates.empty() ? nullptr : u.overloading.bestCandidate(candidates, has_equal))
        return c->function;
    }
  }
  return best;
}

// Whether a volatile object can be copied, or assigned to another one.
bool Classes::takesVolatile(const Record &r, bool is_assignment) {
  return std::ranges::any_of(functionsOf(u, r, is_assignment ? u.lookup.id_assign : u.lookup.id_ctor),
                             [&](const Function *f) {
                               return f->special != SpecialMember::None && !f->type->params.empty() &&
                                      (!is_assignment || (f->type->method_quals & QualType::Volatile)) &&
                                      (!sourceType(*f)->isReference() || sourceType(*f).element().isVolatile());
                             });
}

bool Classes::isAccessibleFrom(const Function &f, const Record &r, const Field *field) {
  if (f.access == Access::Public || (!field && f.access == Access::Protected) || !u.options.access_control)
    return true;
  const Record &owner = *f.parent;
  if (&owner == &r || std::ranges::find(owner.friends, &r) != owner.friends.end())
    return true;
  for (const DeclScope *s = r.members.parent; s; s = s->parent)
    if (s->owner == &owner)
      return true;
  return r.instance && r.instance->from && std::ranges::find(owner.friends, r.instance->from) != owner.friends.end();
}

// Sets what a defaulted or deleted function does and whether it can exist. An inherited constructor is a default one
// for all but its base.
void Classes::finishDefaulted(const Cx &cx, Function &f, Deletion *why) {
  if (!f.inherited() && (f.special == SpecialMember::None || !(f.is_defaulted || f.is_deleted)))
    return;
  Record &r = *f.parent;
  const SpecialMember kind = f.inherited() ? SpecialMember::DefaultConstructor : f.special;
  const bool is_later = f.is_defaulted_later;
  if (is_later && kind != SpecialMember::Destructor && !hasOpenNoexcept(f) && !why)
    f.is_exception_known = true;
  const bool is_copy = kind == SpecialMember::CopyConstructor || kind == SpecialMember::CopyAssignment;
  const bool is_move = kind == SpecialMember::MoveConstructor || kind == SpecialMember::MoveAssignment;
  const bool is_assignment = assigns(kind);
  const bool is_const = is_copy && sourceType(f)->isReference() && sourceType(f).element().isConst();
  bool is_trivial = !r.is_dynamic || (kind == SpecialMember::Destructor && !f.is_virtual), is_deleted = false;
  if ((!r.virtual_bases.empty() && kind != SpecialMember::Destructor) || f.type->is_variadic)
    is_trivial = false;
  bool is_constexpr = r.virtual_bases.empty() || u.since(LangOptions::CXX26);
  // Before C++20 a constexpr constructor initializes everything.
  const bool needs_values = kind == SpecialMember::DefaultConstructor && !u.since(LangOptions::CXX20);
  // What can throw is looked at when somebody asks: a default initializer or the operand of noexcept need not even fit.
  bool throws = false, is_open = kind == SpecialMember::DefaultConstructor && r.has_field_initializer;
  // `part`: null for a base. Returns true.
  auto reject = [&](const Record &m, const Field *part, const char *verb, const std::string &what,
                    const Function *by = nullptr) {
    if (why && why->reason.empty())
      *why = {part ? part->loc : placeOfDefinition(u, r),
              (!part        ? "base class '" + u.print(m.type) + "'"
               : part->name ? (r.is_union ? "variant field '" : "field '") + std::string(part->name->name) + "'"
                            : "an anonymous member") +
                  verb + what,
              by && by->is_deleted ? by : nullptr};
    return is_deleted = true;
  };
  // Whether a constructor of `r` is deleted for the destructor of a part. As in clang, a deleted destructor of a union
  // member does not count if a member has a default initializer.
  auto lacks_destructor = [&](const Record &m, const Field *field) {
    // Nothing calls the destructor of an anonymous union. Its constructors look at those of the variant members.
    if (field && field->is_anonymous && m.is_union)
      return false;
    if (!m.destructor || m.destructor->is_deleted)
      return (kind != SpecialMember::DefaultConstructor || !r.is_union || !r.has_field_initializer) &&
             reject(m, field, " has ", "a deleted destructor", m.destructor);
    return !isAccessibleFrom(*m.destructor, r, field) && reject(m, field, " has ", "an inaccessible destructor");
  };
  visitSubobjects(r, kind, [&](const Record &m, const Field *field, bool is_mutable, bool is_virtual) {
    if (kind == SpecialMember::DefaultConstructor && field &&
        (r.is_union ? hasValueInside(*field) : hasInitializer(*field))) {
      is_trivial = false;
      is_deleted |= lacks_destructor(m, field);
      return;
    }
    // The assignments of a lambda are deleted, but are still trivial with a const or a deleted part.
    const bool is_lambda_assignment = is_assignment && r.is_lambda;
    const bool on_const = is_assignment && field && isTopConst(field->type) && !is_lambda_assignment;
    // The implicit functions of the class of the part do not take volatile objects.
    if (field && (is_copy || is_move) && !field->is_anonymous && isTopVolatile(field->type) &&
        !takesVolatile(m, is_assignment)) {
      reject(m, field, " is ", "volatile");
      return;
    }
    const bool has_trivial = m.trivial_members & bitOf(kind);
    if (!on_const && hasPlain(m, kind) && (is_assignment || hasUsableDestructor(m)) && (has_trivial || !r.is_union)) {
      is_trivial &= has_trivial;
      is_constexpr &= !needs_values || m.has_constexpr_constructor;
      return;
    }
    if (!field && inheritedFor(f, m, is_virtual)) {
      is_deleted |= lacks_destructor(m, field);
      return;
    }
    const bool is_const_source = is_move ? field && isTopConst(field->type) : is_const && !is_mutable;
    const Function *g = selectSpecial(cx, m, kind, is_const_source, on_const);
    const bool is_variant = r.is_union && field;
    is_trivial &= kind == SpecialMember::DefaultConstructor || kind == SpecialMember::Destructor
                      ? has_trivial
                      // A template can be chosen although the part has a trivial copy.
                      : (is_const && !is_mutable && has_trivial && (!g || g->special == kind)) ||
                            (g && (g->is_trivial || (is_lambda_assignment && g->is_deleted)));
    // A using-declaration can name an operator of a base that `m` has twice. A definition that calls it is ill-formed, so
    // it has to be written and cannot be trivial.
    if (SmallVector<uint32_t> path; g && g->parent != &m && findBasePath(m, *g->parent, path) > 1)
      is_trivial = false;
    if (g && !g->type.isNoexcept() && !g->attrs.nothrow) {
      const bool is_unknown = hasOpenNoexcept(*g) || ((g->is_defaulted || g->inherited()) && !g->is_exception_known);
      (is_unknown ? is_open : throws) = true;
    }
    // The implicit one would take a non-const reference, whatever overload resolution finds for a const source,
    // [dcl.fct.def.default].
    if (is_const && f.is_defaulted && !f.is_implicit && copiesNonConstOnly(m, kind)) {
      const std::string copy = std::string("copy ") + (is_assignment ? "assignment operator" : "constructor");
      if (u.since(LangOptions::CXX20))
        reject(m, field, " has ", "no " + copy + " for a const object");
      else if (!std::exchange(is_deleted, true))
        cx.fail(f.loc, "the parameter for this explicitly-defaulted " + copy +
                           " is const, but a member or base requires it to be non-const");
      return;
    }
    if (!g || g->is_deleted || !isAccessibleFrom(*g, r, field) || (is_variant && !g->is_trivial)) {
      if (!(is_variant && kind == SpecialMember::DefaultConstructor && r.has_field_initializer))
        reject(m, field, " has ",
               (!g                                ? "no "
                : g->is_deleted                   ? "a deleted "
                : !isAccessibleFrom(*g, r, field) ? "an inaccessible "
                                                  : "a non-trivial ") +
                   (kind == SpecialMember::Destructor ? "destructor" : Operators::nameOf(kind)),
               g);
      return;
    }
    is_constexpr &= g->is_constexpr || (g->is_trivial && !needs_values);
    // A constructor destroys what it has built when a later part throws.
    if (kind != SpecialMember::Destructor && !is_assignment)
      is_deleted |= lacks_destructor(m, field);
  });
  for (const Field *field : r.fields) {
    const QualType type = elementOf(field->type);
    if (kind == SpecialMember::DefaultConstructor) {
      if (hasInitializer(*field)) {
        is_trivial = false;
        continue;
      }
      is_constexpr &= !needs_values || r.is_union || type->isRecord() || isUnnamedBitField(*field);
      if (type->isReference())
        reject(r, field, " of reference type '", u.print(type) + "' would not be initialized");
      if (isTopConst(field->type) && !r.is_union && !u.init.hasDefaultValue(cx, type) && !field->is_anonymous)
        reject(r, field, " of const-qualified type '", u.print(field->type) + "' would not be initialized");
    }
    if (is_assignment && !type->isRecord() && (type->isReference() || isTopConst(field->type)))
      reject(r, field, type->isReference() ? " is of reference type '" : " is of const-qualified type '",
             u.print(field->type) + "'");
    if (is_copy && type->kind == TypeKind::RValueReference)
      reject(r, field, " is of rvalue reference type '", u.print(field->type) + "'");
  }
  // [class.default.ctor]/2: also if the members have default initializers. That of an anonymous union deletes the one
  // of the class around it.
  if (kind == SpecialMember::DefaultConstructor && r.is_union && !r.fields.empty() &&
      std::ranges::all_of(r.fields, [](const Field *field) { return isTopConst(field->type); })) {
    is_deleted = true;
    if (why && why->reason.empty())
      *why = {placeOfDefinition(u, r), "all data members are const-qualified"};
  }
  if (why)
    return;
  if (f.inherited()) {
    f.is_deleted |= is_deleted, f.is_constexpr &= is_constexpr;
    return;
  }
  f.is_trivial = is_trivial && !is_later && !(kind == SpecialMember::Destructor && f.is_virtual);
  if (!f.is_defaulted)
    return;
  f.is_deleted |= is_deleted;
  if (kind == SpecialMember::DefaultConstructor && !is_deleted && r.is_union && !r.has_field_initializer &&
      !r.fields.empty())
    is_constexpr = u.since(LangOptions::CXX20);
  // [dcl.fct.def.default]/3: the function can only be declared constexpr if the implicit one would be.
  const auto *const tree = as<Fn>(f).tree;
  if (tree && !f.is_implicit && !is_later && !is_deleted && !is_constexpr && !isInTemplate(r) &&
      (tree->specifiers->is_constexpr || tree->specifiers->is_consteval) &&
      !u.since(r.virtual_bases.empty() ? LangOptions::CXX23 : LangOptions::CXX26))
    cx.fail(f.loc, "defaulted " + Operators::nameOf(kind) + " of '" + u.print(r.type) + "' cannot be constexpr");
  f.is_constexpr |= is_constexpr && !is_deleted && !is_later;
  if (!f.type.isNoexcept() && !hasOpenNoexcept(f) && !f.is_exception_known && (throws || !is_open)) {
    f.is_exception_known = true;
    if (!throws)
      setNoexcept(u, f, true);
  }
  if (is_move && is_deleted)
    f.is_hidden = true;
}

std::string Classes::explainDeleted(const Cx &cx, const Function &deleted) {
  if (cx.errors->isQuiet() || cx.failed())
    return "";
  std::string notes;
  const Function *f = &deleted;
  // That of an explicit specialization is where it is specialized.
  auto place_of = [&](const Function &g) {
    const FunctionTree *const t = as<Fn>(g).tree;
    return u.diags.place(t && !g.is_implicit ? u.tokens[t->base + t->extent.at].loc : g.loc);
  };
  for (size_t i = 0; f && i != Unit::max_notes; ++i) {
    if (f->inherited() && f->inherited()->is_deleted) {
      f = f->inherited();
      continue;
    }
    const bool is_comparison = f->special == SpecialMember::None;
    if (!f->inherited() && !f->is_defaulted)
      return notes + place_of(*f) + "note: '" + u.operators.nameOf(*f) + "' has been explicitly marked deleted here\n";
    if (!f->inherited() && !f->is_implicit)
      notes += place_of(*f) + "note: explicitly defaulted function was implicitly deleted here\n";
    if (is_comparison && !f->inherited())
      return notes;
    const Record &r = *f->parent;
    const SpecialMember kind = f->inherited() ? SpecialMember::DefaultConstructor : f->special;
    const std::string what = f->inherited()                      ? "constructor inherited by"
                             : kind == SpecialMember::Destructor ? "destructor of"
                                                                 : Operators::nameOf(kind) + " of";
    Deletion why;
    Attempt attempt(cx);
    finishDefaulted(attempt.cx, const_cast<Function &>(*f), &why);
    if (why.reason.empty() && kind == SpecialMember::Destructor && f->is_virtual)
      why = {placeOfDefinition(u, r), "no 'operator delete' can be called for it"};
    if (why.reason.empty() && (kind == SpecialMember::CopyConstructor || kind == SpecialMember::CopyAssignment)) {
      if (r.is_lambda)
        return notes + u.diags.place(r.loc) + "note: lambda expression begins here\n";
      for (const Identifier *name : {u.lookup.id_ctor, u.lookup.id_assign})
        for (const Function *move : functionsOf(u, r, name))
          if (why.reason.empty() && !move->is_implicit &&
              (move->special == SpecialMember::MoveConstructor || move->special == SpecialMember::MoveAssignment))
            why = {move->loc, "it has a user-declared " + Operators::nameOf(move->special)};
    }
    if (!why.reason.empty())
      notes += u.diags.place(why.loc) + "note: " + what + " '" + u.print(r.type) + "' is implicitly deleted because " +
               why.reason + "\n";
    f = why.by;
  }
  return notes;
}

void Classes::finishDefaultedLater(const Cx &cx, Function &f, SourceLoc loc) {
  finishDefaulted(cx, f);
  const bool is_special = f.special != SpecialMember::None;
  if (!cx.failed() && (is_special ? f.is_deleted : !comparesMembers(f)))
    cx.fail(loc, "defaulting this " + (is_special ? Operators::nameOf(f.special) : kindOfComparison(f)) +
                     " would delete it after its first declaration");
}

bool Classes::destroysNoexcept(const Record &r) {
  bool throws = false;
  visitSubobjects(r, SpecialMember::Destructor, [&](const Record &m, const Field *, bool, bool) {
    throws |= m.destructor && !u.decls.isNoexcept(*m.destructor);
  });
  return !throws;
}

bool Classes::isImplicitNoexcept(Fn &f) {
  if (f.type.isNoexcept())
    return true;
  if (f.is_exception_known)
    return false;
  if (f.is_defaulted && f.special == SpecialMember::None) {
    // A comparison is as its parts are.
    f.is_exception_known = true;
    if (!comparesMembers(f) || !f.body || canAnyThrow(*f.body))
      return false;
    setNoexcept(u, f, true);
    return true;
  }
  if (!(f.inherited() || f.is_defaulted) || f.is_deleted)
    return false;
  f.is_exception_known = true;
  // An inherited constructor is a default one for all but its base.
  const SpecialMember kind = f.inherited() ? SpecialMember::DefaultConstructor : f.special;
  const bool is_default = kind == SpecialMember::DefaultConstructor;
  const bool is_copy = kind == SpecialMember::CopyConstructor || kind == SpecialMember::CopyAssignment;
  const bool is_const = is_copy && sourceType(f)->isReference() && sourceType(f).element().isConst();
  bool throws = false;
  Body body;
  BodyState state{body};
  Errors errors(u);
  Cx cx = u.decls.contextOf(as<Class>(*f.parent), state, errors);
  // The default initializers decide.
  if (is_default && f.parent->has_field_initializer) {
    const Body *initializers = &body;
    if (std::ranges::any_of(f.parent->fields,
                            [](const Field *m) { return m->type->isReference() && hasInitializer(*m); })) {
      // A reference to a temporary is an error in the body, but not if only a trait asks for the constructor.
      cx.initialized_object = u.nodes.opaque(cx, u.types.pointerTo(f.parent->type), f.loc);
      for (const Field *m : f.parent->fields)
        if (hasInitializer(*m))
          u.decls.fieldInitializer(cx, as<FieldDecl>(const_cast<Field &>(*m)), f.loc);
      cx.initialized_object = NodeId::None;
    } else {
      if (!u.decls.checkBody(f) || !f.body)
        return false;
      initializers = f.body;
    }
    throws = canAnyThrow(*initializers);
  }
  visitSubobjects(*f.parent, kind, [&](const Record &m, const Field *field, bool is_mutable, bool is_virtual) {
    if (is_default && field && hasInitializer(*field))
      return;
    const Function *g = field ? nullptr : inheritedFor(f, m, is_virtual);
    if (!g)
      g = selectSpecial(cx, m, kind, is_const && !is_mutable);
    throws |= g && !u.decls.isNoexcept(*g);
  });
  if (!throws)
    setNoexcept(u, f, true);
  return !throws;
}

bool Classes::canThrow(const Body &b, const Node &n) {
  if (n.flags & Node::Unevaluated)
    return false;
  auto throws = [&](const Decl *f) { return !u.decls.isNoexcept(as<Function>(*f)); };
  switch (n.kind) {
  case NodeKind::Call: {
    const Node &callee = b[n.a];
    if (callee.type->isPointer() && callee.type.element().isNoexcept())
      return false;
    if (callee.is(NodeKind::Decay) && b[callee.a].is(NodeKind::DeclRef))
      return throws(b[callee.a].decl);
    return !callee.is(NodeKind::VirtualCallee) || throws(callee.decl);
  }
  case NodeKind::Construct:
    return throws(n.decl);
  case NodeKind::Destroy:
    return n.decl && throws(n.decl);
  case NodeKind::Delete: {
    const QualType type = elementOf(b[n.a].type.element());
    const Function *const destructor = type->isRecord() ? type->record->destructor : nullptr;
    if (destructor && destructor->is_virtual)
      return throws(destructor);
    return throws(n.decl) || (destructor && !(n.extra & DeleteDestroying) && throws(destructor));
  }
  case NodeKind::Throw:
    return true;
  case NodeKind::BuiltinCall:
    return n.extra == unsigned(hir::Builtin::coro_resume) || n.extra == unsigned(hir::Builtin::coro_destroy);
  case NodeKind::DynamicCast:
    return n.extra;
  case NodeKind::TypeInfoOf:
    // *p for a null pointer.
    return n.a != NodeId::None && b[n.a].is(NodeKind::Deref) && b[b[n.a].a].type->isPointer();
  case NodeKind::New:
    return throws(b.news[uint32_t(n.a)].allocate);
  default:
    return false;
  }
}

bool Classes::canAnyThrow(const Body &b, uint32_t start) {
  auto is_destroyed_quietly = [&](QualType type) {
    type = elementOf(type);
    return !type->isRecord() || !type->record->destructor || u.decls.isNoexcept(*type->record->destructor);
  };
  for (uint32_t i = start; i != b.nodes.size(); ++i) {
    const Node n = b[NodeId(i)];
    if (n.flags & Node::Unevaluated)
      continue;
    if (canThrow(b, n) || (n.is(NodeKind::CompoundLiteral) && !is_destroyed_quietly(n.type)))
      return true;
    if (n.is(NodeKind::Call) || n.is(NodeKind::Construct))
      for (NodeId arg : n.is(NodeKind::Call) ? b.list(n) : b.argsOf(n))
        if (!b[arg].isLValue() && !is_destroyed_quietly(b[arg].type))
          return true;
  }
  return false;
}

//===----------------------------------------------------------------------===//
// Virtual functions
//===----------------------------------------------------------------------===//

// Whether `f`, which overrides a function that throws nothing, may throw. A condition is not read here.
bool Classes::throwsMore(const Fn &f) {
  if (f.is_implicit || f.is_defaulted || f.is_deleted || f.attrs.nothrow || !f.tree)
    return false;
  const FunctionTypeTree &type = *f.tree->type->function;
  if (const ExprTree *value = type.noexcept_value)
    return value->kind == ExprKind::Bool && !value->is_true;
  return type.may_throw || (!type.has_noexcept && f.function_kind != FunctionKind::Destructor);
}

// Of virtual functions with the name of f in the nearest classes that have some, without those that one of `members`
// overrides or names.
static unsigned countHidden(const Record &r, const Function &f, std::span<Decl *const> members) {
  unsigned count = 0;
  for (const BaseClass &b : r.bases) {
    bool is_there = false;
    for (const Function *g : b.record->virtual_functions)
      if (g->parent == b.record && g->name == f.name && g->function_kind == f.function_kind) {
        is_there = true;
        count += std::ranges::none_of(members, [&](const Decl *m) {
          return m == g ||
                 (m->kind == DeclKind::Function && as<Function>(m)->type && isSameSignature(as<Function>(*m), *g));
        });
      }
    if (!is_there)
      count += countHidden(*b.record, f, members);
  }
  return count;
}

// A function that is not virtual but has `word`.
bool Classes::refuseSpecifier(const Cx &cx, const Fn &f, std::string_view word) {
  const Token *at = &u.tokens[f.tree->base + f.tree->extent.at];
  while (!at->is(Tok::Eof) && !(at->is(Tok::Identifier) && at->ident->name == word))
    ++at;
  SmallVector<Decl *> members;
  u.lookup.ownMembers(as<Class>(*f.parent), f.name, members);
  const unsigned num_hidden = countHidden(*f.parent, f, members);
  const std::string marked = "marked '" + std::string(word) + "'";
  return cx.failTo(at->loc, num_hidden ? "non-virtual member function " + marked + " hides virtual member function" +
                                             (num_hidden > 1 ? "s" : "")
                                       : "only virtual member functions can be " + marked);
}

// Calls `fn` with the functions of the bases of `r` that `f` overrides, until it returns false. Returns whether it
// never does.
template <class F> static bool visitOverridden(const Function &f, const Record &r, F fn) {
  for (const BaseClass &b : r.bases) {
    if (!b.record->is_polymorphic)
      continue;
    const Function *found = nullptr;
    for (const std::span<Function *const> functions : {b.record->virtual_functions, b.record->immediate_functions})
      for (const Function *g : functions)
        if (g->parent == b.record && isSameSignature(f, *g))
          found = g;
    if (found ? !fn(*found) : !visitOverridden(f, *b.record, fn))
      return false;
  }
  return true;
}

// Whether `f`, a static function or one with an explicit object, has the name and parameters of a virtual function of a
// base. Qualifiers of the object do not count.
static bool hidesVirtual(const Function &f, const Record &r) {
  const auto params = std::span(f.type->canonical->params).subspan(f.hasExplicitObject());
  return std::ranges::any_of(r.bases, [&](const BaseClass &b) {
    return b.record->is_polymorphic &&
           (std::ranges::any_of(b.record->virtual_functions,
                                [&](const Function *g) {
                                  return g->name == f.name && g->function_kind == f.function_kind &&
                                         g->type->is_variadic == f.type->is_variadic &&
                                         (f.function_kind != FunctionKind::Conversion ||
                                          g->type.element()->canonical == f.type.element()->canonical) &&
                                         std::ranges::equal(g->type->canonical->params, params);
                                }) ||
            hidesVirtual(f, *b.record));
  });
}

bool Classes::findOverridden(const Cx &cx, Function &f) {
  if (f.function_kind == FunctionKind::Constructor || (f.instance && f.instance->from))
    return true;
  if (f.is_static_member || f.hasExplicitObject()) {
    if (!f.type || !f.parent || !hidesVirtual(f, *f.parent))
      return true;
    return cx.failTo(f.loc, f.hasExplicitObject() ? "an explicit object parameter cannot appear in a virtual function"
                                                  : "'static' member function '" + u.operators.nameOf(f) +
                                                        "' overrides a virtual function in a base class");
  }
  auto name = [&] { return "'" + u.operators.nameOf(f) + "'"; };
  // False after an error.
  auto check = [&](const Function &g) {
    if (g.is_final)
      return cx.failTo(f.loc, "declaration of " + name() + " overrides a 'final' function");
    if (f.is_deleted != g.is_deleted && !f.is_defaulted && !f.is_implicit)
      return cx.failTo(f.loc, std::string(f.is_deleted ? "deleted" : "non-deleted") + " function " + name() +
                                  " cannot override a " + (g.is_deleted ? "deleted" : "non-deleted") + " function");
    if (f.type->convention != g.type->convention)
      return cx.failTo(f.loc, "virtual function " + name() + " has different calling convention attributes ('" +
                                  u.print(f.type) +
                                  "') than the function it overrides (which has calling "
                                  "convention '" +
                                  u.print(g.type) + "')");
    if (g.type.isNoexcept() && !f.type.isNoexcept() && throwsMore(as<Fn>(f)))
      return cx.failTo(f.loc, more_lax);
    auto has_condition = [](const Function &x) {
      const FunctionTree *const t = as<Fn>(x).tree;
      return t && t->type->function->noexcept_value;
    };
    // The class has to be complete for that.
    if (!f.type.isNoexcept() && !f.is_implicit && !f.is_defaulted && !f.is_deleted &&
        (has_condition(f) || has_condition(g)))
      u.overriders.push({as<Fn>(&f), as<Fn>(&g)});
    QualType to = g.type.element();
    const QualType from = f.type.element();
    if (g.has_deduced_result && u.init.containsAuto(to) && as<Fn>(g).is_defined && !as<Fn>(g).is_body_pending) {
      u.decls.checkBody(as<Fn>(const_cast<Function &>(g)));
      to = g.type.element();
    }
    if (f.function_kind == FunctionKind::Destructor || u.overloading.isSame(from, to))
      return true;
    if (from->kind != to->kind || !(to->isPointer() || to->isReference()) || !from.element()->isRecord() ||
        !to.element()->isRecord())
      return cx.failTo(f.loc, "virtual function " + name() + " has a different return type ('" + u.print(from) +
                                  "') than the function it overrides (which has return type '" + u.print(to) + "')");
    auto fail = [&](const std::string &reason) {
      return cx.failTo(f.loc, "return type of virtual function " + name() +
                                  " is not covariant with the return type of the function it overrides (" + reason +
                                  ")");
    };
    auto &derived = as<Class>(*from.element()->record);
    const Record &base = *to.element()->record;
    if (derived.is_open)
      return true;
    if (&derived != &base) {
      // Of this class and those around it the bases are known.
      if (derived.completed != State::InProgress && !u.decls.complete(derived))
        return fail("'" + u.print(from.element()) + "' is incomplete");
      if (!isDerivedFrom(derived, base))
        return fail("'" + u.print(from) + "' is not derived from '" + u.print(to) + "'");
      SmallVector<uint32_t> path;
      if (findBasePath(derived, base, path) > 1)
        return fail("ambiguous conversion from derived class '" + u.print(derived.type) + "' to base class '" +
                    u.print(base.type) + "'");
      if (!u.operators.mayUseBase(cx, derived, base)) {
        const bool is_protected = std::ranges::any_of(
            derived.bases, [&](const BaseClass &b) { return b.record == &base && b.access == Access::Protected; });
        return cx.failTo(f.loc, "invalid covariant return for virtual function: '" + u.print(base.type) + "' is a " +
                                    (is_protected ? "protected" : "private") + " base class of '" +
                                    u.print(derived.type) + "'");
      }
    }
    if (from.quals() != to.quals())
      return fail("'" + u.print(from) + "' has different qualifiers than '" + u.print(to) + "'");
    if (from.element().quals() & ~to.element().quals())
      return fail("class type '" + u.print(from) +
                  "' does not have the same cv-qualification as or less cv-qualification than class type '" +
                  u.print(to) + "'");
    return true;
  };
  bool overrides = false;
  if (!visitOverridden(f, *f.parent, [&](const Function &g) {
        overrides = true;
        if (u.references)
          u.references->addOverride(f, g);
        return check(g);
      }))
    return false;
  if (overrides)
    f.is_virtual = true;
  if (f.is_virtual && isConstrained(f))
    return cx.failTo(cx.loc(declaratorOf(f)->requires_clause->extent),
                     "virtual function cannot have a requires clause");
  if (overrides)
    return true;
  if (f.is_override && f.is_virtual)
    return cx.failTo(f.loc, name() + " marked 'override' but does not override any member functions");
  if (f.is_override || (f.is_final && !f.is_virtual))
    return refuseSpecifier(cx, as<Fn>(f), f.is_override ? "override" : "final");
  if (f.is_pure && !f.is_virtual)
    return cx.failTo(f.loc, name() + " is not virtual and cannot be declared pure");
  return true;
}

// Calls `fn` for each subobject of a base with its offset, and for the class itself, until it returns true.
template <class F> static bool visitBases(const Record &r, const Record &c, uint64_t offset, F &fn) {
  if (fn(c, offset))
    return true;
  return std::ranges::any_of(c.bases, [&](const BaseClass &b) {
    return visitBases(r, *b.record, b.is_virtual ? findVirtualBase(r, b.record)->offset : offset + b.offset, fn);
  });
}

Overrider Classes::overriderOf(const Record &r, const Function &f) {
  Overrider result{&f, 0};
  auto visit = [&](const Record &c, uint64_t offset) {
    if (&c != f.parent)
      return false;
    result = finalOverrider(r, f, {&c, offset});
    return true;
  };
  visitBases(r, r, 0, visit);
  return result;
}

// What a call of `f` of a base runs for an object of the class `r`, or null.
const Function *Classes::overriderIn(const Record &r, const Function &f) {
  const Function *result = nullptr;
  auto visit = [&](const Record &c, uint64_t offset) {
    if (&c == f.parent)
      result = finalOverrider(r, f, {&c, offset}).function;
    return result != nullptr;
  };
  visitBases(r, r, 0, visit);
  return result;
}

// Whether a function of any base stays pure in the class.
bool Classes::hasPureFunction(const Record &r) {
  auto visit = [&](const Record &c, uint64_t offset) {
    return std::ranges::any_of(c.virtual_functions, [&](const Function *f) {
      // One that overrides others is in the list of its own class.
      if (f->parent != &c || !f->is_pure)
        return false;
      const Overrider o = finalOverrider(r, *f, {&c, offset});
      return o.function && o.function->is_pure;
    });
  };
  return visitBases(r, r, 0, visit);
}

bool Classes::checkFinalOverriders(const Cx &cx, const Record &r) {
  auto visit = [&](auto &self, const Record &c, uint64_t offset) -> bool {
    for (const Function *f : c.virtual_functions)
      if (f->parent == &c && finalOverrider(r, *f, {&c, offset}).is_ambiguous)
        return cx.failTo(r.loc, "virtual function '" + u.print(c.type) + "::" + u.operators.nameOf(*f) +
                                    "' has more than one final overrider in '" + u.print(r.type) + "'");
    return std::ranges::all_of(
        c.bases, [&](const BaseClass &b) { return b.is_virtual || self(self, *b.record, offset + b.offset); });
  };
  return std::ranges::all_of(r.virtual_bases, [&](const VirtualBase &b) { return visit(visit, *b.record, b.offset); });
}

//===----------------------------------------------------------------------===//
// Implicit members
//===----------------------------------------------------------------------===//

static Var *createParameter(Unit &u, Function &f, QualType type, std::string_view name, SourceLoc loc) {
  Var *v = u.create<Var>(DeclKind::Variable, loc, u.lookup.special(name), type);
  v->is_parameter = v->is_local = true;
  v->typed = State::Known;
  v->function = &f;
  return v;
}

// A member that no tree declares.
static Fn *createMember(Unit &u, Class &c, FunctionKind kind, Identifier *name, QualType type, SourceLoc loc) {
  Fn *f = u.create<Fn>(DeclKind::Function, loc, name, type);
  f->scope = &c.members;
  f->parent = &c;
  f->env = c.inner;
  f->typed = State::Known;
  f->function_kind = kind;
  f->linkage = c.linkage;
  f->is_linkonce = f->linkage == Linkage::External;
  f->is_implicit = f->is_defaulted = f->is_defined = f->is_inline = f->has_inline_keyword = true;
  return f;
}

Fn *Classes::declareImplicit(const Cx &cx, Class &c, SpecialMember kind, bool is_const) {
  const bool is_destructor = kind == SpecialMember::Destructor, is_assignment = assigns(kind);
  const bool is_move = kind == SpecialMember::MoveConstructor || kind == SpecialMember::MoveAssignment;
  SmallVector<QualType> params;
  if (!is_destructor && kind != SpecialMember::DefaultConstructor)
    params.push_back(u.types.referenceTo(is_const ? c.type.with(QualType::Const) : c.type, is_move));
  const QualType result = is_assignment ? u.types.referenceTo(c.type, false) : u.types.voidType();
  const SourceLoc loc = placeOfDefinition(u, c);
  Fn *f = createMember(u, c,
                       is_destructor   ? FunctionKind::Destructor
                       : is_assignment ? FunctionKind::Operator
                                       : FunctionKind::Constructor,
                       is_destructor   ? u.lookup.special("~")
                       : is_assignment ? u.lookup.id_assign
                                       : u.lookup.id_ctor,
                       u.types.function(result, params, true, false), loc);
  f->first_loc = loc;
  f->op = is_assignment ? Tok::Equal : Tok::Eof;
  f->special = kind;
  f->order = 1;
  f->num_required = params.size();
  f->has_no_variables = !params.empty();
  c.implicit.push_back(f, u.arena);
  if (is_destructor)
    c.destructor = f;
  if (is_destructor || is_assignment)
    findOverridden(cx, *f);
  return f;
}

void Classes::createOther(Function &f) {
  Variable *other = createParameter(u, f, sourceType(f), "<other>", f.loc);
  f.params = u.arena.copy(std::span<Variable *const>(&other, 1));
}

void Classes::findPlainMembers(Class &c, uint8_t kinds) const {
  const uint8_t assignments = bitOf(SpecialMember::CopyAssignment) | bitOf(SpecialMember::MoveAssignment),
                create = bitOf(SpecialMember::DefaultConstructor);
  uint8_t trivial = c.is_dynamic ? 0 : 0xff;
  if (c.is_open || c.is_lambda || !c.virtual_bases.empty())
    kinds = 0;
  if (c.has_field_initializer)
    kinds &= ~create;
  // A class with a plain copy that has no plain move declares no move: its copy is used.
  auto with_moves = [](uint8_t kinds) -> uint8_t {
    if (kinds & bitOf(SpecialMember::CopyConstructor))
      kinds |= bitOf(SpecialMember::MoveConstructor);
    if (kinds & bitOf(SpecialMember::CopyAssignment))
      kinds |= bitOf(SpecialMember::MoveAssignment);
    return kinds;
  };
  auto add_part = [&](const Record &r) {
    kinds &= with_moves(as<Class>(r).plain_members);
    trivial &= with_moves(r.trivial_members);
    if (!hasUsableDestructor(r))
      kinds &= assignments;
  };
  for (const BaseClass &b : c.bases)
    add_part(*b.record);
  for (const Field *f : c.fields) {
    const QualType type = elementOf(f->type);
    if (type->isReference() || isTopConst(f->type))
      kinds &= ~(create | assignments);
    if (type->kind == TypeKind::RValueReference || (type->isRecord() && isTopVolatile(f->type)))
      kinds = 0;
    if (type->isRecord())
      add_part(*type->record);
  }
  // Parts of a union have to be trivial.
  if (c.is_union)
    kinds &= trivial;
  // finish() has to know whether another one is constexpr.
  kinds &= trivial | ~create;
  c.plain_members = kinds;
  c.trivial_members = kinds & trivial;
  c.nontrivial_members = kinds & ~trivial;
}

void Classes::declareWaiting(Class &c) {
  const uint8_t kinds = std::exchange(c.waiting_members, 0);
  Cx cx;
  cx.errors = &u.loud, cx.env = c.inner;
  for (const SpecialMember kind :
       {SpecialMember::DefaultConstructor, SpecialMember::CopyConstructor, SpecialMember::CopyAssignment,
        SpecialMember::MoveConstructor, SpecialMember::MoveAssignment}) {
    if (!(kinds & bitOf(kind)))
      continue;
    const bool is_copy = kind == SpecialMember::CopyConstructor || kind == SpecialMember::CopyAssignment;
    Fn *f = declareImplicit(cx, c, kind, /*is_const=*/is_copy);
    f->is_trivial = c.trivial_members & bitOf(kind);
    f->is_exception_known = true;
    f->is_constexpr = kind != SpecialMember::DefaultConstructor || c.has_constexpr_constructor;
    setNoexcept(u, *f, true);
  }
}

// A defaulted <=> brings a defaulted == with it if the class says nothing about ==. Returns the members.
SmallVector<Function *> Classes::declareImplicitEqual(Class &c) {
  Identifier *const name = u.lookup.special("operator==");
  if (!membersOf(u, c, u.lookup.special("operator==")).empty() ||
      std::ranges::any_of(c.friends, [&](const Decl *d) { return d->name == name; }))
    return {};
  SmallVector<Function *> found = functionsOf(u, c, u.lookup.special("operator<=>"));
  for (const Decl *d : c.friends)
    if (d->kind == DeclKind::Function)
      found.push_back(const_cast<Function *>(as<Function>(d)));
  SmallVector<Function *> members;
  for (const Function *ship : found) {
    if (!ship->is_defaulted || ship->function_kind != FunctionKind::Operator || ship->op != Tok::Spaceship)
      continue;
    // [class.compare.default]/4: defaulted in the member-specification, not by a definition behind a template.
    if (const FunctionTree *const tree = as<Fn>(*ship).tree; tree && !tree->is_defaulted)
      continue;
    Fn *f = cloneFunction(*ship, ship->loc);
    f->name = name;
    f->op = Tok::EqualEqual;
    f->order = ship->order;
    f->is_implicit = true, f->has_deduced_result = false, f->declared_result = {};
    setResultType(*f, u.types.get(TypeKind::Bool));
    c.implicit.push_back(f, u.arena);
    if (f->parent)
      members.push_back(f);
    else
      c.friend_functions.push_back(f, u.arena);
  }
  return members;
}

// Adds virtual ones to `functions`.
bool Classes::declareImplicitMembers(const Cx &cx, Class &c, SmallVector<Function *> &functions) {
  SmallVector<Function *> destructors;
  std::ranges::copy_if(functions, std::back_inserter(destructors),
                       [](const Function *f) { return f->function_kind == FunctionKind::Destructor; });
  // One of several destructors is that of the class.
  for (Function *f : destructors)
    if (!c.destructor ||
        (u.deduction.satisfiesConstraints(*f) &&
         (!u.deduction.satisfiesConstraints(*c.destructor) || u.deduction.compareConstraints(*f, *c.destructor) > 0)))
      c.destructor = f;
  if (c.destructor && isConstrained(*c.destructor)) {
    if (!u.deduction.satisfiesConstraints(*c.destructor))
      return cx.failTo(c.loc, "no viable destructor found for class '" + u.print(c.type) + "'");
    for (const Function *f : destructors)
      if (f != c.destructor && u.deduction.satisfiesConstraints(*f) &&
          u.deduction.compareConstraints(*c.destructor, *f) <= 0)
        return cx.failTo(c.loc, "destructor of class '" + u.print(c.type) + "' is ambiguous");
  }
  Function *const destructor =
      c.destructor ? nullptr : declareImplicit(cx, c, SpecialMember::Destructor, /*is_const=*/false);
  uint32_t special = 0;
  for (const Identifier *name : {u.lookup.id_ctor, u.lookup.id_assign})
    for (const Function *f : functionsOf(u, c, name))
      if (!f->inherited())
        special |= bitOf(f->special);
  const bool has_copy = special & bitOf(SpecialMember::CopyConstructor),
             has_move = special & bitOf(SpecialMember::MoveConstructor),
             has_copy_assignment = special & bitOf(SpecialMember::CopyAssignment),
             has_move_assignment = special & bitOf(SpecialMember::MoveAssignment),
             has_destructor = !c.destructor->is_implicit;
  // Inherited constructors do not count.
  const Lookup::Found constructors = membersOf(u, c, u.lookup.id_ctor);
  const bool has_constructor = std::ranges::any_of(constructors, [&](const Decl *d) {
    return d->scope == &c.members && !(d->kind == DeclKind::Template ? as<Template>(d)->inherited != nullptr
                                                                     : as<Function>(d)->inherited() != nullptr);
  });
  // Whether each part can be copied from a const object.
  auto takes_const = [&](SpecialMember kind) {
    bool result = true;
    visitSubobjects(c, kind, [&](const Record &m, const Field *, bool, bool) {
      if (!hasPlain(m, kind) && copiesNonConstOnly(m, kind))
        result = false;
    });
    return result;
  };
  // Since C++20 a lambda that captures nothing is like other classes.
  const bool is_plain_lambda = c.is_lambda && !c.has_capture && u.since(LangOptions::CXX20);
  const bool has_none = !has_copy && !has_move && !has_copy_assignment && !has_move_assignment,
             has_moves = has_none && !has_destructor;
  auto is_template = [](const Decl *d) { return d->kind == DeclKind::Template; };
  if (has_none && !c.inherits_default_constructor && std::ranges::none_of(constructors, is_template)) {
    uint8_t kinds = bitOf(SpecialMember::CopyConstructor);
    if (!has_constructor)
      kinds |= bitOf(SpecialMember::DefaultConstructor);
    if (has_moves)
      kinds |= bitOf(SpecialMember::MoveConstructor);
    // That of a derived class can override any other one.
    if (membersOf(u, c, u.lookup.id_assign).empty())
      kinds |= bitOf(SpecialMember::CopyAssignment) | (has_moves ? bitOf(SpecialMember::MoveAssignment) : 0);
    findPlainMembers(c, kinds);
  }
  auto add_virtual = [&](Function *f) {
    if (f->is_virtual)
      functions.push_back(f);
  };
  auto declare = [&](SpecialMember kind, bool is_copy, bool is_deleted) {
    if (hasPlain(c, kind))
      return;
    Function *f = declareImplicit(cx, c, kind, is_copy && takes_const(kind));
    f->is_deleted = is_deleted;
    add_virtual(f);
  };
  if (c.inherits_default_constructor ? !(special & bitOf(SpecialMember::DefaultConstructor))
                                     : !has_constructor && (!c.is_lambda || is_plain_lambda))
    declare(SpecialMember::DefaultConstructor, false, false);
  SmallVector<Function *> equal;
  if (u.since(LangOptions::CXX20))
    equal = declareImplicitEqual(c);
  const bool cannot_copy = has_move || has_move_assignment, cannot_assign = c.is_lambda && !is_plain_lambda;
  if (!has_copy)
    declare(SpecialMember::CopyConstructor, true, cannot_copy);
  if (!has_copy_assignment)
    declare(SpecialMember::CopyAssignment, true, cannot_copy || cannot_assign);
  if (has_moves) {
    declare(SpecialMember::MoveConstructor, false, false);
    declare(SpecialMember::MoveAssignment, false, cannot_assign);
  }
  // The order of the ABI for the virtual table: assignments, destructor, ==.
  if (destructor)
    functions.push_back(destructor);
  for (Function *f : equal)
    findOverridden(cx, *f), add_virtual(f);
  return !cx.failed();
}

// What a lambda without captures converts to a pointer with. Its operator leads to it, and it to what the pointer
// leads to.
Fn &Classes::createLambdaConversion(Class &c, Function &op) {
  const QualType type = u.types.method(op.type, 0, 0, u.decls.typeOf(op).isNoexcept());
  Fn *invoke = createMember(u, c, FunctionKind::Plain, u.lookup.special("__invoke"), type, op.loc);
  u.decls.makeParameters(as<Fn>(op));
  std::vector<Variable *> params;
  for (const Variable *p : op.params)
    params.push_back(createParameter(u, *invoke, p->type, "<argument>", p->loc));
  invoke->params = u.arena.copy(std::span<Variable *const>(params));
  invoke->num_required = params.size();
  invoke->is_static_member = true;
  Fn *conversion = createMember(
      u, c, FunctionKind::Conversion, u.lookup.id_conversion,
      u.types.method(u.types.function(u.types.pointerTo(type), {}, true, false), QualType::Const, 0, true), op.loc);
  invoke->is_constexpr = conversion->is_constexpr = true;
  u.lambdas.link(op, *conversion, *invoke);
  return *conversion;
}

Fn *Classes::cloneFunction(const Function &g, SourceLoc loc) {
  Fn *f = u.arena.create<Fn>(as<Fn>(g));
  f->loc = loc;
  f->symbol = 0, f->name_number = 0, f->order = 0, f->body = nullptr, f->this_param = nullptr;
  f->is_used = f->is_emitted = f->is_body_parsed = f->is_body_pending = false;
  f->is_defined = f->is_inline = true;
  f->typed = State::Known, f->checked = f->exception_known = State::Unknown, f->frame = nullptr;
  std::vector<Variable *> params;
  for (const Variable *p : g.params) {
    Var *v = u.arena.create<Var>(as<Var>(*p));
    v->slot = ~0u;
    v->function = f;
    params.push_back(v);
  }
  f->params = u.arena.copy(std::span<Variable *const>(params));
  f->setPacks({}, u.arena);
  return f;
}

// A constructor that gives its arguments to the one of the base.
Fn *Classes::inheritConstructor(Class &c, Function &g, SourceLoc loc) {
  Fn *f = cloneFunction(g, loc);
  f->parent = &c;
  f->scope = &c.members;
  f->access = g.access;
  f->ownRare(u.arena).inherited = &g;
  f->instance = nullptr;
  f->is_defaulted = f->is_trivial = f->is_exception_known = false;
  setNoexcept(u, *f, false);
  f->linkage = c.linkage;
  f->is_linkonce = f->linkage == Linkage::External;
  return f;
}

// Nothing can pass a variable number of arguments on. So for each list of them, an inherited constructor `f` that
// takes them has a copy whose parameters are all of the arguments, `args`.
Function &Classes::passingOn(const Cx &cx, Function &f, std::span<const NodeId> args) {
  SmallVector<QualType> types;
  for (NodeId a : args)
    types.push_back(cx.typeOf(a).unqualified());
  const size_t num_named = f.type->params.size();
  const auto [first, last] = u.variadic_copies.equal_range(&f);
  for (auto it = first; it != last; ++it)
    if (std::ranges::equal(std::span(it->second->type->params).subspan(num_named), std::span(types).subspan(num_named),
                           [](QualType a, QualType b) { return a->canonical == b->canonical; }))
      return *it->second;
  u.decls.makeParameters(as<Fn>(f));
  Fn *copy = cloneFunction(f, f.loc);
  std::copy(f.type->params.begin(), f.type->params.end(), types.begin());
  copy->type = u.types.method(u.types.function(f.type.element(), types, true, false), 0, 0, f.type.isNoexcept());
  std::vector<Variable *> params(copy->params.begin(), copy->params.end());
  for (size_t i = num_named; i != types.size(); ++i)
    params.push_back(createParameter(u, *copy, types[i], "<argument>", f.loc));
  copy->params = u.arena.copy(std::span<Variable *const>(params));
  // The name must differ from that of an inherited constructor with these parameters.
  static constexpr std::string_view tag[] = {"va"};
  copy->attrs.ownRare(u.arena).abi_tags = tag;
  copy->linkage = Linkage::Internal;
  copy->is_linkonce = false;
  const auto [also, end] = u.also_inherited.equal_range(&f);
  SmallVector<Function *> others;
  for (auto it = also; it != end; ++it)
    others.push_back(it->second);
  for (Function *g : others)
    u.also_inherited.emplace(copy, g);
  u.variadic_copies.emplace(&f, copy);
  return *copy;
}

// The constructor or template that is inherited in the end.
static const Function *inheritedBy(const Function &f) { return f.inherited(); }
static const Template *inheritedBy(const Template &t) { return t.inherited; }
template <class T> static const T *originOf(const T *d) {
  while (inheritedBy(*d))
    d = inheritedBy(*d);
  return d;
}

// How many parts of the object get the constructor that `f` inherits in the end. `known`: virtual bases that count.
size_t Classes::countInherited(const Function &f, SmallVector<const Record *> &known) const {
  if (!f.inherited())
    return 1;
  auto count = [&](const Function &g) -> size_t {
    if (std::ranges::any_of(f.parent->bases,
                            [&](const BaseClass &b) { return b.record == g.parent && b.is_virtual; })) {
      if (std::ranges::find(known, g.parent) != known.end())
        return 0;
      known.push_back(g.parent);
    }
    return countInherited(g, known);
  };
  size_t n = count(*f.inherited());
  const auto [first, last] = u.also_inherited.equal_range(&f);
  for (auto it = first; it != last; ++it)
    n += count(*it->second);
  return n;
}

bool Classes::checkInherited(const Cx &cx, const Function &f, SourceLoc loc) {
  SmallVector<const Record *> known;
  return u.also_inherited.empty() || countInherited(f, known) <= 1 ||
         cx.failTo(loc, "constructor of '" + std::string(originOf(&f)->parent->name->name) +
                            "' inherited from multiple base class subobjects");
}

// The constructor of the direct or virtual base `base` that `f`, one of the derived class, stands for; or null.
// `is_virtual`: a virtual base. The object can have another one of the same type: struct C : A, B {}, where B has the
// virtual base A.
Function *Classes::inheritedFor(const Function &f, const Record &base, bool is_virtual) {
  auto is_part = [&](const Function &own, const Function &g) {
    return g.parent == &base && std::ranges::any_of(own.parent->bases, [&](const BaseClass &b) {
             return b.record == &base && b.is_virtual == is_virtual;
           });
  };
  // A virtual base can be behind several that inherit the constructor.
  for (const Function *own = &f; Function *g = own->inherited(); own = g) {
    if (is_part(*own, *g))
      return g;
    if (!is_virtual)
      break;
  }
  const auto [first, last] = u.also_inherited.equal_range(&f);
  const auto it = std::find_if(first, last, [&](const auto &also) { return is_part(f, *also.second); });
  return it != last ? it->second : nullptr;
}

bool Classes::inheritConstructors(const Cx &cx, Class &c, Class &base, SourceLoc loc) {
  c.inherits_constructors = true;
  if (!u.decls.complete(base))
    return u.nodes.failIncomplete(cx, base.type, loc, "base class"), false;
  // Those of two bases are ambiguous, unless they are the one of a virtual base.
  SmallVector<Function *> own = functionsOf(u, c, u.lookup.id_ctor);
  SmallVector<const Function *> others;
  for (const Function *f : own)
    if (f->inherited())
      others.push_back(f);
  erase_if(own, [](const Function *f) { return f->inherited(); });
  for (Function *f : own)
    if (!u.decls.typed(as<Fn>(*f)))
      return false;
  Lookup::Found found, own_templates;
  u.lookup.constructorsOf(c, own_templates);
  erase_if(own_templates, [&](const Decl *d) {
    return d->kind != DeclKind::Template || d->scope != &c.members || inheritedBy(*as<Template>(d));
  });
  // [class.default.ctor]/1: template <class... T> A(T...); is a default constructor, too.
  auto is_default = [&](const Decl *d) {
    const Function *const f = d->kind == DeclKind::Template ? u.overloading.signatureOf(*d) : nullptr;
    return f && !f->num_required;
  };
  // The class gets no implicit one then, so that an inherited one is a candidate: the own one can have constraints.
  const bool has_default =
      std::ranges::any_of(own_templates, is_default) ||
      std::ranges::any_of(own, [](const Function *f) { return f->special == SpecialMember::DefaultConstructor; });
  for (Function *g : functionsOf(u, base, u.lookup.id_ctor)) {
    if (g->special != SpecialMember::None && g->special != SpecialMember::DefaultConstructor)
      continue;
    // CWG2799: the class gets an implicit one.
    c.inherits_default_constructor |= g->special == SpecialMember::DefaultConstructor && !has_default;
    if (g->type->params.empty() && !g->type->is_variadic && !has_default)
      continue;
    // The class has its own instead of the inherited one.
    if (std::ranges::any_of(own, [&](const Function *f) { return u.overloading.hidesInherited(*f, *g); }))
      continue;
    const auto same = std::ranges::find(others, originOf(g), [](const Function *f) { return originOf(f); });
    if (same != others.end())
      u.also_inherited.emplace(*same, g);
    else
      c.implicit.push_back(inheritConstructor(c, *g, loc), u.arena);
  }
  u.lookup.constructorsOf(base, found);
  c.inherits_default_constructor |= !has_default && std::ranges::any_of(found, is_default);
  for (Decl *d : found)
    if (d->kind == DeclKind::Template &&
        std::ranges::none_of(own_templates, [&](const Decl *t) { return u.overloading.hidesInherited(*t, *d); })) {
      const auto same = std::ranges::find(c.inherited_templates, originOf<Template>(as<Tmpl>(d)),
                                          [](const Tmpl *t) { return originOf<Template>(t); });
      if (same != c.inherited_templates.end())
        u.also_inherited_templates.emplace(*same, as<Tmpl>(d));
      else
        c.inherited_templates.push_back(&u.templates.inheritTemplate(c, as<Tmpl>(*d)), u.arena);
    }
  return true;
}

//===----------------------------------------------------------------------===//
// Complete classes
//===----------------------------------------------------------------------===//

// Whether other fields may be where it is.
static bool hasNoSize(const Field &f) {
  return f.is_no_unique_address && f.type->isRecord() && f.type->record->is_empty;
}

// Whether `x` or the class of an object at its beginning is a base of `r`: these two have different addresses.
static bool isBaseAtBeginning(const Record &r, const Record &x) {
  if (isDerivedFrom(r, x))
    return true;
  // [class.prop]: members without a size count wherever they are.
  bool is_first = true;
  for (const Field *f : x.fields) {
    if (Classes::isUnnamedBitField(*f))
      continue;
    const bool has_no_size = hasNoSize(*f);
    if (const QualType type = elementOf(f->type);
        type->isRecord() && (is_first || has_no_size) && isBaseAtBeginning(r, *type->record))
      return true;
    is_first &= x.is_union || has_no_size;
  }
  return is_first && std::ranges::any_of(x.bases, [&](const BaseClass &b) {
           return !b.record->is_empty && isBaseAtBeginning(r, *b.record);
         });
}

// Whether the class or a base has a member. It can be empty then, too.
static bool hasFields(const Record &r) {
  return !r.fields.empty() || std::ranges::any_of(r.bases, [](const BaseClass &b) { return hasFields(*b.record); });
}

// Like hasFields, but unnamed bit-fields do not count.
static bool hasMembers(const Record &r) {
  return !std::ranges::all_of(r.fields, [](const Field *f) { return Classes::isUnnamedBitField(*f); }) ||
         std::ranges::any_of(r.bases, [](const BaseClass &b) { return hasMembers(*b.record); });
}

static void addBases(const Record &r, SmallVectorImpl<const Record *> &out) {
  for (const BaseClass &b : r.bases)
    out.push_back(b.record), addBases(*b.record, out);
}

static bool isUsers(const Function &f) { return f.is_defaulted_later || (!f.is_defaulted && !f.is_deleted); }

// Whether the function can decide which file has the virtual table: for Arm no declaration of it is inline, otherwise
// none in the class.
static bool isKeyFunction(Unit &u, const Function &f, bool is_arm_abi) {
  if (f.is_pure || f.is_implicit)
    return false;
  const FunctionTree *tree = as<Fn>(f).tree;
  auto is_inline = [](const FunctionTree &t) {
    const Specifiers *s = t.specifiers;
    return s && (s->is_inline || s->is_constexpr || s->is_consteval);
  };
  if (!tree)
    return !f.is_inline;
  if (is_inline(*tree) || tree->is_definition || tree->is_defaulted || tree->is_deleted)
    return false;
  if (is_arm_abi)
    u.readDefinitions(tree);
  return !is_arm_abi || !tree->definition || !is_inline(*tree->definition);
}

static bool isConstexprConstructorTemplate(const DeclTree *m) {
  const DeclTree *f = m->kind == DeclTreeKind::Template ? as<TemplateTree>(m)->pattern : nullptr;
  return f && f->kind == DeclTreeKind::Function && as<FunctionTree>(f)->function_kind == FunctionKind::Constructor &&
         as<FunctionTree>(f)->specifiers &&
         (as<FunctionTree>(f)->specifiers->is_constexpr || as<FunctionTree>(f)->specifiers->is_consteval);
}

// Another class is complete.
void Classes::numberAgain() {
  for (Class *c : std::exchange(numbered_later, {})) {
    SmallVector<Function *> own;
    std::ranges::copy_if(c->virtual_functions, std::back_inserter(own),
                         [&](const Function *f) { return f->parent == c; });
    if (!numberVirtualFunctions(*c, own, u.arena) || (c->primary && isNumberedLater(*c->primary)))
      numbered_later.push(c);
  }
}

bool Classes::finish(const Cx &cx, Class &c, std::span<Field *const> fields, std::span<Fn *const> members,
                     const Attributes &attrs) {
  const bool is_cxx17 = u.since(LangOptions::CXX17), is_cxx20 = u.since(LangOptions::CXX20);
  SmallVector<Function *> functions(members.begin(), members.end());
  const Lookup::Found constructors = membersOf(u, c, u.lookup.id_ctor);
  for (size_t i = 0; i != fields.size(); ++i) {
    Field &f = *fields[i];
    f.index = i;
    // Without constructors a field may have the name of the class.
    if (c.name && f.name == c.name && !constructors.empty())
      return cx.failTo(f.loc, "member '" + std::string(c.name->name) + "' has the same name as its class");
    if (hasInitializer(f) && std::exchange(c.has_field_initializer, true) && c.is_union)
      return cx.failTo(f.loc, "initializing multiple members of union");
    std::string message;
    if (f.type->isReference() && c.is_union)
      message = "union member '" + std::string(f.name->name) + "' has reference type '" + u.print(f.type) + "'";
    const bool is_flexible = f.type->isArray() && f.type->is_unbounded;
    if (is_flexible && i + 1 != fields.size() && !c.is_union)
      message = "flexible array member '" + std::string(f.name->name) + "' with type '" + u.print(f.type) +
                "' is not at the end of " + (c.is_class_keyword ? "class" : "struct");
    else if (is_flexible && std::ranges::any_of(c.bases, [](const BaseClass &b) {
               return b.is_virtual || !b.record->virtual_bases.empty();
             }))
      message = "flexible array member '" + std::string(f.name->name) + "' not allowed in " +
                (c.is_class_keyword ? "class" : "struct") + " which has a virtual base class";
    if (!message.empty() && !(cx.fail(f.loc, std::move(message)), cx.errors->goOn()))
      return false;
    if (f.type->isReference())
      continue;
    if (const QualType type = is_flexible ? f.type.element() : f.type; !u.nodes.tryComplete(type)) {
      if (!cx.failed())
        u.nodes.failIncomplete(cx, type, f.loc, "field");
      return false;
    }
    c.has_flexible_array |= is_flexible || (f.type->isRecord() && f.type->record->has_flexible_array);
    if (!checkConcrete(cx, f.type, f.loc, "field"))
      return false;
    if (is_flexible && u.init.needsDestructor(f.type))
      return cx.failTo(f.loc, "flexible array member '" + std::string(f.name->name) + "' of type '" + u.print(f.type) +
                                  "' with non-trivial destruction");
  }
  c.fields = u.arena.copy(fields);
  bool has_virtual = false;
  for (Function *f : functions) {
    if (!findOverridden(cx, *f) && !cx.errors->goOn())
      return false;
    has_virtual |= f->is_virtual;
    c.has_user_constructor |= f->function_kind == FunctionKind::Constructor;
  }
  std::vector<VirtualBase> virtual_bases;
  auto add_virtual = [&](Record *b) {
    if (std::ranges::none_of(virtual_bases, [&](const VirtualBase &v) { return v.record == b; }))
      virtual_bases.push_back({b, 0, 0});
  };
  c.is_empty = true;
  c.is_polymorphic = c.is_dynamic = has_virtual;
  const Record *first_with_fields = nullptr;
  bool has_base_with_members = false;
  for (const BaseClass &b : c.bases) {
    for (const VirtualBase &v : b.record->virtual_bases)
      add_virtual(v.record);
    if (b.is_virtual)
      add_virtual(b.record);
    c.is_empty &= b.record->is_empty && !b.is_virtual;
    c.is_polymorphic |= b.record->is_polymorphic;
    c.is_dynamic |= b.record->is_dynamic || b.is_virtual;
    c.has_reference_field |= b.record->has_reference_field;
    c.has_mutable_field |= b.record->has_mutable_field;
    c.is_standard_layout &= b.record->is_standard_layout && !b.is_virtual;
    c.is_cxx11_standard_layout &= b.record->is_cxx11_standard_layout && !b.is_virtual;
    if (!b.record->is_empty || hasFields(*b.record)) {
      c.is_standard_layout &= !first_with_fields;
      first_with_fields = b.record;
    }
    if (hasMembers(*b.record)) {
      c.is_cxx11_standard_layout &= !has_base_with_members;
      has_base_with_members = true;
    }
  }
  if (c.is_standard_layout && c.bases.size() > 1) {
    SmallVector<const Record *> all;
    addBases(c, all);
    std::ranges::sort(all);
    c.is_standard_layout = std::ranges::adjacent_find(all) == all.end();
  }
  c.virtual_bases = u.arena.copy(std::span<const VirtualBase>(virtual_bases));
  c.is_dynamic |= !virtual_bases.empty();
  c.is_empty &= !c.is_dynamic;
  c.is_pod = c.bases.empty() && !c.is_dynamic && !c.has_field_initializer &&
             std::ranges::none_of(functions, [](const Function *f) {
               return f->function_kind == FunctionKind::Destructor && isUsers(*f);
             });
  bool has_nonpublic = false;
  const auto first_member = std::ranges::find_if(c.fields, [](const Field *f) { return !isUnnamedBitField(*f); });
  for (const Field *f : c.fields) {
    const QualType type = elementOf(f->type);
    const bool has_no_size = f->is_bit_field ? !f->bit_width : hasNoSize(*f);
    if (!has_no_size)
      c.is_empty = false;
    if (isUnnamedBitField(*f))
      continue;
    has_nonpublic |= f->access != Access::Public;
    c.is_standard_layout &= f->access == (*first_member)->access;
    c.is_cxx11_standard_layout &= f->access == (*first_member)->access;
    c.has_mutable_field |= f->is_mutable;
    c.has_reference_field |= type->isReference();
    c.has_const_field |= isTopConst(f->type);
    if (type->isReference())
      c.is_pod = c.is_standard_layout = c.is_cxx11_standard_layout = false;
    if (type->isRecord()) {
      c.is_pod &= type->record->is_pod;
      c.is_standard_layout &= type->record->is_standard_layout;
      c.is_cxx11_standard_layout &= type->record->is_cxx11_standard_layout;
      if (c.is_standard_layout && !c.bases.empty() && (c.is_union || f == *first_member || has_no_size))
        c.is_standard_layout = !isBaseAtBeginning(c, *type->record);
      if (c.is_cxx11_standard_layout && !c.bases.empty() && f == *first_member && f->type->isRecord() &&
          std::ranges::any_of(c.bases, [&](const BaseClass &b) { return b.record == type->record; }))
        c.is_cxx11_standard_layout = false;
      c.has_mutable_field |= type->record->has_mutable_field;
      c.has_reference_field |= type->record->has_reference_field && f->is_anonymous;
    }
  }
  if (first_with_fields && !c.fields.empty())
    c.is_standard_layout = false;
  // In C++11, unnamed bit-fields of a base do not count: struct B { char : 1; }; struct D : B { int i; };
  if (has_base_with_members && first_member != c.fields.end())
    c.is_cxx11_standard_layout = false;
  c.is_standard_layout &= !c.is_dynamic;
  c.is_cxx11_standard_layout &= !c.is_dynamic;

  // Without the user's constructors a list initializes the members.
  bool has_user_provided_constructor = false;
  for (const Decl *d : constructors) {
    if (d->kind == DeclKind::Template) {
      const FunctionTree *f = as<FunctionTree>(as<Tmpl>(d)->tree->pattern);
      c.has_user_constructor = true;
      has_user_provided_constructor |= !f->is_deleted || (is_cxx17 && f->specifiers && f->specifiers->is_explicit);
      c.is_pod &= f->is_deleted;
    } else if (d->kind == DeclKind::Function) {
      const auto &f = as<Function>(*d);
      has_user_provided_constructor |= isUsers(f) || (is_cxx17 && f.is_explicit);
      c.is_pod &= !isUsers(f);
    }
  }
  for (const Function *f : functionsOf(u, c, u.lookup.id_assign))
    if (f->special == SpecialMember::CopyAssignment)
      c.is_pod &= !isUsers(*f);
  c.is_aggregate = !(is_cxx20 ? c.has_user_constructor : has_user_provided_constructor) && !c.inherits_constructors &&
                   !has_nonpublic && !has_virtual && !c.is_lambda && !c.is_polymorphic && c.virtual_bases.empty();
  for (const BaseClass &b : c.bases)
    c.is_aggregate &= is_cxx17 && b.access == Access::Public;
  if (!u.since(LangOptions::CXX14) && c.has_field_initializer)
    c.is_aggregate = false;

  c.trivial_members = c.nontrivial_members = 0;
  if (!declareImplicitMembers(cx, c, functions))
    return false;
  // Destructors come first: the constructors look at them.
  Function &destructor = *c.destructor;
  if (!destructor.type.isNoexcept() && !hasOpenNoexcept(destructor) && !destructor.is_exception_known &&
      !destructor.is_defaulted && destroysNoexcept(c))
    destructor.type = u.types.method(destructor.type, 0, 0, true);
  finishDefaulted(cx, destructor);
  // findOverridden compares what is written. Without that the members decide.
  const bool has_noexcept_base = destructor.is_virtual && std::ranges::any_of(c.bases, [](const BaseClass &b) {
                                   const Function *f = b.record->destructor;
                                   return f && f->is_virtual && f->type.isNoexcept();
                                 });
  if (has_noexcept_base && !destructor.is_deleted && !destructor.type.isNoexcept() && !hasOpenNoexcept(destructor) &&
      !throwsMore(as<Fn>(destructor)) && !u.decls.isNoexcept(destructor) &&
      !(cx.fail(destructor.loc, more_lax), cx.errors->goOn()))
    return false;
  c.has_trivial_destructor = destructor.is_trivial && !destructor.is_deleted;
  auto count = [&](const Function &f) {
    (f.is_trivial ? c.trivial_members : c.nontrivial_members) |= bitOf(f.special);
  };
  count(destructor);
  SmallVector<const Function *> special;
  if (hasPlain(c, SpecialMember::DefaultConstructor)) {
    // Before C++20 a constexpr constructor initializes everything.
    c.has_constexpr_constructor =
        is_cxx20 ||
        ((!c.is_union || c.fields.empty()) &&
         std::ranges::all_of(c.bases, [](const BaseClass &b) { return b.record->has_constexpr_constructor; }) &&
         std::ranges::all_of(c.fields, [](const Field *f) {
           const QualType type = elementOf(f->type);
           return isUnnamedBitField(*f) || (type->isRecord() && type->record->has_constexpr_constructor);
         }));
  }
  for (const Identifier *name : {u.lookup.id_ctor, u.lookup.id_assign})
    for (Function *f : functionsOf(u, c, name)) {
      finishDefaulted(cx, *f);
      c.has_constexpr_constructor |= f->is_constexpr && f->function_kind == FunctionKind::Constructor &&
                                     f->special != SpecialMember::CopyConstructor &&
                                     f->special != SpecialMember::MoveConstructor;
      if (f->special != SpecialMember::None)
        special.push_back(f);
    }
  c.waiting_members = c.plain_members;
  c.is_pod &= !has_nonpublic && !c.is_lambda;

  const ClassTree *tree = c.tree && c.tree->definition ? c.tree->definition : c.tree;
  if (!layOut(c, attrs.align, attrs.packed, tree ? tree->pack() : 0, /*is_cxx=*/true, u.options.target))
    return cx.failTo(c.loc, "'" + u.print(c.type) + "' is too large");
  if (attrs.alignas_token && attrs.align && attrs.align < c.align &&
      !(cx.fail(c.loc, "requested alignment is less than minimum alignment of " + std::to_string(c.align) +
                           " for type '" + u.print(c.type) + "'"),
        cx.errors->goOn()))
    return false;
  c.is_transparent_union = attrs.transparent_union && c.is_union;
  c.may_alias = attrs.may_alias;
  noteOffsets(u, c);
  SmallVector<Function *> immediate;
  std::ranges::copy_if(functions, std::back_inserter(immediate),
                       [](const Function *f) { return f->is_virtual && f->is_consteval; });
  c.immediate_functions = u.arena.copy(std::span<Function *const>(immediate));
  erase_if(functions, [](const Function *f) { return !f->is_virtual || f->is_consteval; });
  if (c.is_dynamic && (!numberVirtualFunctions(c, functions, u.arena) || (c.primary && isNumberedLater(*c.primary))))
    numbered_later.push(&c);
  if (c.is_dynamic && !c.virtual_bases.empty() && !checkFinalOverriders(cx, c))
    return false;
  c.has_conversions = !membersOf(u, c, u.lookup.id_conversion).empty() ||
                      std::ranges::any_of(c.bases, [](const BaseClass &b) { return b.record->has_conversions; });
  c.is_complete = true;
  c.is_being_defined = false;
  if (!numbered_later.empty())
    numberAgain();
  const uint8_t copies =
      c.plain_members & (bitOf(SpecialMember::CopyConstructor) | bitOf(SpecialMember::MoveConstructor));
  bool can_copy = copies, is_copy_trivial = !(copies & ~c.trivial_members), has_users = isUsers(destructor);
  // Constraints can need functions of the complete class.
  for (const Function *f : special) {
    // Only those count that constraints do not remove.
    if (isConstrained(*f) ? !u.deduction.satisfiesConstraints(*f)
                          : std::ranges::any_of(special, [&](const Function *g) {
                              return isConstrained(*g) && g->special == f->special && isSameSignature(*g, *f) &&
                                     u.deduction.satisfiesConstraints(*g);
                            }))
      continue;
    count(*f);
    if (f->special == SpecialMember::CopyConstructor || f->special == SpecialMember::MoveConstructor)
      can_copy |= !f->is_deleted, is_copy_trivial &= f->is_deleted || f->is_trivial, has_users |= isUsers(*f);
  }
  auto is_trivial = [&](SpecialMember kind) {
    return (c.trivial_members & bitOf(kind)) && !(c.nontrivial_members & bitOf(kind));
  };
  c.has_trivial_default_constructor =
      hasPlain(c, SpecialMember::DefaultConstructor) || std::ranges::any_of(special, [](const Function *f) {
        return f->special == SpecialMember::DefaultConstructor && f->is_trivial && !f->is_deleted;
      });
  c.is_passed_as_bytes = can_copy && is_copy_trivial && (destructor.is_trivial || destructor.is_deleted);
  if (!c.is_passed_as_bytes && can_copy && !c.is_dynamic && (attrs.trivial_abi || !has_users)) {
    // Like clang, the attribute has no effect if a part is not passed as bytes.
    bool has_attribute = attrs.trivial_abi, are_bytes = true;
    auto add = [&](const Record &part) { has_attribute |= part.has_trivial_abi, are_bytes &= part.is_passed_as_bytes; };
    for (const BaseClass &b : c.bases)
      add(*b.record);
    for (const Field *f : c.fields)
      if (const QualType type = elementOf(f->type); type->isRecord())
        add(*type->record);
    c.is_passed_as_bytes = c.has_trivial_abi = has_attribute && are_bytes;
  }
  c.has_trivial_copy = can_copy && is_copy_trivial;
  c.is_trivially_copyable =
      is_trivial(SpecialMember::Destructor) &&
      !(c.nontrivial_members & (bitOf(SpecialMember::CopyConstructor) | bitOf(SpecialMember::MoveConstructor) |
                                bitOf(SpecialMember::CopyAssignment) | bitOf(SpecialMember::MoveAssignment)));
  // On macOS, POD for the purpose of layout uses C++11 triviality and C++11 standard-layout, which are known here.
  if (u.options.target.isMacOS() && isTrivial(c) && c.is_cxx11_standard_layout)
    c.data_size = c.nonvirtual_size = c.size;
  if (destructor.is_virtual && !destructor.is_deleted) {
    unsigned flags = 0;
    // [class.dtor]: without a function that frees it an implicit one is deleted; for another its definition is wrong.
    Attempt attempt(cx);
    Function *f = u.operators.findDelete(attempt.cx, c.type, false, false, flags, c.loc);
    if (!attempt.failed())
      destructor.setDeallocate(f, flags, u.arena);
    else if (destructor.is_defaulted)
      destructor.is_deleted = true;
  }
  for (const Function *f : c.virtual_functions)
    if (const Overrider o = f->parent == &c ? Overrider{f, 0} : overriderOf(c, *f); o.function && o.function->is_pure)
      c.is_abstract = true;
  if (!c.is_abstract)
    c.is_abstract =
        std::ranges::any_of(c.bases, [](const BaseClass &b) { return b.record->is_abstract; }) && hasPureFunction(c);
  if (c.is_abstract && !c.virtual_bases.empty()) {
    SmallVector<Function *> defaulted = functionsOf(u, c, u.lookup.id_ctor);
    defaulted.insert(defaulted.begin(), &destructor);
    for (Function *f : defaulted)
      if ((f->is_defaulted || f->inherited()) && f->is_deleted)
        f->is_deleted = f->inherited() && f->inherited()->is_deleted, finishDefaulted(cx, *f);
  }
  // [class.virtual]/17, where findOverridden() does not know yet whether a defaulted function is deleted.
  for (const Function *f : c.virtual_functions)
    if (f->parent == &c && f->is_deleted && f->is_defaulted &&
        !visitOverridden(*f, c, [](const Function &g) { return g.is_deleted; })) {
      const std::string notes = explainDeleted(cx, *f);
      cx.fail(f->loc, "deleted function '" + u.operators.nameOf(*f) + "' cannot override a non-deleted function");
      u.addNotes(notes);
      break;
    }
  if (!isInTemplate(c))
    for (const Function *f : functions)
      if (!c.key_function && isKeyFunction(u, *f, u.options.target.isMacOS()))
        c.key_function = f;
  // clang does not ask for a destructor of a union with a member that has a non-trivial one.
  const bool is_undestroyed =
      c.is_union && destructor.is_deleted && destructor.is_defaulted &&
      std::ranges::any_of(c.fields, [](const Field *f) {
        const QualType type = elementOf(f->type);
        return type->isRecord() && !(type->record->trivial_members & bitOf(SpecialMember::Destructor));
      });
  c.is_literal =
      is_cxx20 ? destructor.is_constexpr || is_undestroyed : c.trivial_members & bitOf(SpecialMember::Destructor);
  c.is_literal &=
      c.is_aggregate || c.has_constexpr_constructor || c.is_lambda ||
      (c.trivial_members & bitOf(SpecialMember::DefaultConstructor)) ||
      (tree && std::ranges::any_of(tree->members, isConstexprConstructorTemplate)) ||
      std::ranges::any_of(c.inherited_templates, [](const Tmpl *t) { return isConstexprConstructorTemplate(t->tree); });
  // A union needs one literal member only.
  bool all_literal = true, one_literal = c.fields.empty();
  for (const Field *f : c.fields) {
    const QualType type = elementOf(f->type);
    const bool is_literal = !type.isVolatile() && (!type->isRecord() || type->record->is_literal);
    all_literal &= is_literal, one_literal |= is_literal;
  }
  c.is_literal &= c.is_union ? one_literal : all_literal;
  for (const BaseClass &b : c.bases)
    c.is_literal &= b.record->is_literal;
  return !cx.failed();
}

bool Classes::finishC(const Cx &cx, Class &c, std::span<Field *const> fields, const Attributes &attrs) {
  for (size_t i = 0; i != fields.size(); ++i) {
    Field &f = *fields[i];
    f.index = i;
    const QualType type = f.type;
    if (f.is_bit_field && f.bit_width > widthOf(type))
      return cx.failTo(f.loc, "invalid bit-field");
    if (type->isArray() && type->is_unbounded) {
      // GNU allows it in a union.
      if (i + 1 != fields.size() && !c.is_union)
        return cx.failTo(f.loc, "flexible array member '" + std::string(f.name->name) + "' with type '" +
                                    u.print(type) + "' is not at the end of struct");
      if (!u.nodes.requireComplete(cx, type.element(), f.loc, "field has incomplete type"))
        return false;
      c.has_flexible_array = true;
    } else if (isVariablyModified(type)) {
      return cx.failTo(f.loc, "fields must have a constant size");
    } else if (type->isFunction() || !u.nodes.tryComplete(type)) {
      return cx.failTo(f.loc, "field has incomplete type '" + u.print(type) + "'");
    }
    const QualType element = elementOf(type);
    c.has_const_field |= element.isConst() || (element->isRecord() && element->record->has_const_field);
    c.has_flexible_array |= type->isRecord() && type->record->has_flexible_array;
  }
  c.fields = u.arena.copy(fields);
  const ClassTree *const tree = c.tree->definition;
  if (!layOut(c, attrs.align, attrs.packed, tree->pack(), /*is_cxx=*/false, u.options.target))
    return cx.failTo(c.loc, "'" + u.print(c.type) + "' is too large");
  if (attrs.alignas_token && attrs.align && attrs.align < c.align &&
      !(cx.fail(c.loc, "requested alignment is less than minimum alignment of " + std::to_string(c.align) +
                           " for type '" + u.print(c.type) + "'"),
        cx.errors->goOn()))
    return false;
  c.is_transparent_union = attrs.transparent_union && c.is_union;
  c.may_alias = attrs.may_alias;
  noteOffsets(u, c);
  c.is_complete = true;
  c.is_being_defined = false;
  return true;
}

bool Classes::completeOwnRecord(const Cx &cx, Class &c, std::span<Field *const> fields, SourceLoc loc) {
  c.loc = c.loc ? c.loc : loc;
  const bool has_pointer = c.is_lambda && !c.has_capture && !c.call_operator->hasExplicitObject();
  std::vector<Fn *> functions;
  if (c.call_operator && !c.call_template) {
    functions.push_back(as<Fn>(c.call_operator));
    if (has_pointer) {
      Fn &conversion = createLambdaConversion(c, *c.call_operator);
      c.implicit.push_back(&conversion, u.arena), c.implicit.push_back(conversion.lambda_link(), u.arena);
    }
  }
  if (!finish(cx, c, fields, functions, {}))
    return false;
  // Those of a generic one are made when they are needed.
  c.has_conversions |= has_pointer;
  return true;
}
} // namespace lamvil::front
