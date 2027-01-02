//===- SpecialMembers.cpp - Constructors, destructors, implicit bodies ----===//
#include "Front/Unit.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// this, and nodes for statements
//===----------------------------------------------------------------------===//

NodeId Classes::statement(const Cx &cx, NodeKind kind, SourceLoc loc, NodeId a, NodeId b, NodeId c, NodeId d) {
  return u.nodes.add(cx, kind, u.types.voidType(), loc, a, b, c, d);
}

NodeId Classes::block(const Cx &cx, std::span<const NodeId> statements, uint32_t scope, SourceLoc loc,
                      SourceLoc end_loc) {
  Body &body = cx.body();
  const uint32_t first = body.lists.extend(statements.size());
  std::ranges::copy(statements, body.lists.begin() + first);
  return statement(cx, NodeKind::Block, loc, NodeId(scope), NodeId(first), NodeId(statements.size()), NodeId(end_loc));
}

void Classes::createThis(Function &f) {
  if (!f.parent || f.is_static_member || f.this_param)
    return;
  Var *v = u.create<Var>(DeclKind::Variable, f.loc, u.lookup.special("this"),
                         u.types.pointerTo(objectOf(f)).with(f.type->method_quals & QualType::Restrict));
  v->is_parameter = v->is_local = true;
  v->typed = State::Known;
  v->function = &f;
  f.this_param = v;
}

NodeId Classes::thisPointer(const Cx &cx, SourceLoc loc) {
  if (cx.initialized_object != NodeId::None) {
    if (cx.uses_initialized_object)
      *cx.uses_initialized_object = true;
    return cx.initialized_object;
  }
  if (Operators::isInLambda(cx))
    return u.operators.captureThis(cx, loc);
  if (const Fn *f = cx.function(); f && f->this_param && !cx.is_default_argument)
    return u.nodes.add(cx, NodeKind::Load, f->this_param->type.unqualified(), loc,
                       u.nodes.reference(cx, f->this_param, loc));
  if (const Fn *f = cx.function(); f && f->special != SpecialMember::None && f->hasExplicitObject())
    return u.init.addressOfObject(cx, u.operators.nameVariable(cx, *f->params[0], loc), loc);
  // In the declaration of a member function: only its type matters.
  if (cx.this_type && !cx.is_default_argument)
    return u.nodes.opaque(cx, cx.this_type, loc);
  return cx.fail(loc, "invalid use of 'this' outside of a non-static member function");
}

NodeId Classes::thisObject(const Cx &cx, SourceLoc loc) {
  const NodeId pointer = thisPointer(cx, loc);
  return pointer == Bad ? Bad : u.nodes.dereference(cx, pointer, loc);
}

//===----------------------------------------------------------------------===//
// Constructors
//===----------------------------------------------------------------------===//

// Finds what the initializers of a constructor are for.
bool Classes::findTargets(const Cx &cx, Record &r, std::span<const MemberInitTree> trees, MemberInits &inits) {
  for (const MemberInitTree &tree : trees) {
    const NameTree &name = *tree.name;
    const SourceLoc loc = cx.base ? cx.base[tree.extent.first].loc : 0;
    const Decl *field = nullptr;
    if (!name.isQualified() && !name.has_args && !tree.is_expansion) {
      Lookup::Found found;
      u.lookup.ownMembers(as<Class>(r), name.id, found);
      for (const Decl *d : found)
        if (d->kind == DeclKind::Field)
          field = d;
    }
    inits.has_error |= hasError(tree.args);
    const bool is_unknown = !name.symbol && !name.mask && !name.isQualified() && !name.has_args;
    auto add_target = [&](const Cx &cx) {
      if (field) {
        if (!u.lookup.checkPlaceholder(cx, as<Field>(*field), loc))
          return false;
        if (inits.find(field))
          return cx.failTo(loc, "multiple initializations given for non-static member '" +
                                    std::string(field->name->name) + "'");
        inits.given.push_back({field, &tree, loc, -1});
        return true;
      }
      const QualType type = is_unknown ? QualType() : u.type_trees.ofName(cx, name);
      if (cx.failed())
        return false;
      if (type && type->is_dependent)
        return true;
      if (!type || !type->isRecord())
        return cx.failTo(loc, "member initializer '" +
                                  (type ? u.print(type) : std::string(name.id ? name.id->name : "")) +
                                  "' does not name a non-static data member or base class");
      const Record *b = type->record;
      const bool is_virtual = findVirtualBase(r, b);
      const auto direct = std::ranges::find(r.bases, b, &BaseClass::record);
      if (is_virtual && direct != r.bases.end() && !direct->is_virtual)
        return cx.failTo(loc, "base class initializer '" + u.print(type) +
                                  "' names both a direct base class and an inherited virtual base class");
      if (b != &r && !is_virtual && direct == r.bases.end()) {
        // Only an instance says what is wrong with an initializer that depends on parameters.
        SmallVector<NodeId> args;
        if (!u.exprs.checkList(cx, tree.args, args))
          return false;
        if (std::ranges::any_of(args, [&](NodeId a) { return u.nodes.isOpen(cx, a); }))
          return true;
        return cx.failTo(loc,
                         "type '" + u.print(type) + "' is not a direct or virtual base of '" + u.print(r.type) + "'");
      }
      if (b != &r && inits.find(b))
        return cx.failTo(loc, "multiple initializations given for base '" + u.print(type) + "'");
      inits.given.push_back({b, &tree, loc, cx.pack_index});
      return true;
    };
    if (tree.is_expansion ? u.exprs.expand(cx, name, add_target) : add_target(cx))
      continue;
    // The next one can have an error of its own.
    inits.has_error = true;
    if (!goOn(cx))
      return false;
  }
  return true;
}

bool Classes::goOn(const Cx &cx) {
  cx.state->num_temporaries = 0;
  cx.state->pending_sizes.clear(), cx.state->named_constants.clear();
  return cx.errors->goOn();
}

// The value of a base or member from its parentheses or braces.
NodeId Classes::memberValue(const Cx &outer, QualType type, const MemberInits::Given &given, bool is_base) {
  const Cx cx = outer.withPack(given.pack_index);
  unsigned &num_temporaries = cx.state->num_temporaries;
  const unsigned outer_temporaries = std::exchange(num_temporaries, 0);
  SmallVector<NodeId> args;
  if (!u.exprs.checkList(cx, given.tree->args, args))
    return Bad;
  bool is_list = given.tree->is_list;
  if (const SmallVector<NodeId> items =
          is_base && is_list && !u.nodes.isOpen(cx, args[0]) ? u.init.listOf(cx, args[0]) : SmallVector<NodeId>();
      items.size() == 1 && cx.typeOf(items[0])->isRecord() && cx.typeOf(items[0])->record == type->record)
    args = items, is_list = false;
  NodeId value = is_list ? u.init.initialize(cx, type, args[0], InitKind::Direct, given.loc)
                         : u.init.initializeDirect(cx, type, args, given.loc, is_base);
  if (value == Bad || cx.failed())
    return Bad;
  if (value != NodeId::None)
    value = u.init.fullExpression(cx, value);
  num_temporaries = outer_temporaries;
  return value;
}

// The value of a part of the object from the same part of `other`, for an implicit copy.
NodeId Classes::copyOfPart(const Cx &cx, QualType type, NodeId other, bool is_move, SourceLoc loc, bool with_explicit) {
  if (other == Bad)
    return Bad;
  // The reference itself: other is what it refers to.
  if (type->isReference())
    return u.init.bindReference(cx, type, type->isLValueReference() ? other : u.init.toXValue(cx, other, loc), loc);
  if (type->isArray()) {
    const QualType element = elementOf(type);
    if (!element->isRecord() || element->record->is_trivially_copyable)
      return u.nodes.add(cx, NodeKind::Load, u.types.unqualified(type), loc, other);
    const NodeId index = u.nodes.opaque(cx, u.types.get(TypeKind::Long), loc);
    const QualType pointer = u.types.pointerTo(cx.typeOf(other).element().with(cx.typeOf(other).quals()));
    const NodeId array = u.nodes.rvalue(cx, other);
    NodeId part = u.nodes.dereference(cx, u.nodes.add(cx, NodeKind::PointerAdd, pointer, loc, array, index), loc);
    if (is_move)
      part = u.init.toXValue(cx, part, loc);
    const NodeId value = copyOfPart(cx, type.element(), part, is_move, loc, with_explicit);
    return value == Bad ? Bad : u.nodes.add(cx, NodeKind::Fill, u.types.unqualified(type), loc, value, index);
  }
  if (is_move)
    other = u.init.toXValue(cx, other, loc);
  return type->isRecord() ? u.init.copyClass(cx, type.unqualified(), other, loc, with_explicit)
                          : u.init.convertCopy(cx, type.unqualified(), other, "copying", loc);
}

NodeId Classes::initializeStatement(const Cx &cx, NodeId object, NodeId value, unsigned flags, SourceLoc loc) {
  if (object == Bad || value == Bad)
    return Bad;
  if (flags & OfBase)
    markBaseVariant(cx, value);
  const NodeId s = statement(cx, NodeKind::Initialize, loc, object, value);
  cx.node(s).extra = flags;
  return s;
}

// The constructor builds a part of another object.
void Classes::markBaseVariant(const Cx &cx, NodeId value) {
  Node &n = cx.node(value);
  if (n.is(NodeKind::Construct))
    n.extra |= BaseVariant;
  else if (n.is(NodeKind::FullExpr))
    markBaseVariant(cx, n.a);
}

NodeId Classes::destroyLater(const Cx &cx, NodeId object, unsigned flags, SourceLoc loc) {
  if (object == Bad)
    return Bad;
  const NodeId s = statement(cx, NodeKind::DestroyLater, loc, object);
  cx.node(s).extra = flags;
  const Record &r = *elementOf(cx.typeOf(object))->record;
  const bool is_inherited = flags & OfVirtualBase && cx.function()->function_kind == FunctionKind::Destructor;
  const bool is_known = useDestructor(cx, r, loc,
                                      is_inherited                           ? "inherited virtual base class"
                                      : flags & (OfBase | OfVirtualBase)     ? "base class"
                                      : cx.node(object).is(NodeKind::Member) ? "field of type"
                                                                             : "variable of type");
  return is_known ? s : Bad;
}

// `what` is in front of the type in messages.
bool Classes::useDestructor(const Cx &cx, const Record &r, SourceLoc loc, std::string_view what) {
  if (cx.failed())
    return false;
  if (!r.destructor)
    return true;
  const bool is_part = what.starts_with("base") || what.starts_with("inherited");
  if (const Access access = r.destructor->access;
      access != Access::Public && !u.operators.mayAccess(cx, r, access, is_part ? nullptr : &r))
    return cx.failTo(loc, std::string(what) + " '" + u.print(r.type) + "' has " +
                              (access == Access::Private ? "private" : "protected") + " destructor");
  if (r.destructor->is_deleted) {
    const std::string notes = u.classes.explainDeleted(cx, *r.destructor);
    cx.fail(loc, "attempt to use a deleted function");
    return u.addNotes(notes), false;
  }
  if (!cx.is_unevaluated)
    u.operators.noteBody(cx, *r.destructor), u.decls.isNoexcept(*r.destructor);
  return true;
}

bool Classes::isAddressOfTemporary(const Cx &cx, NodeId e) {
  while (cx.node(e).is(NodeKind::FullExpr) || cx.node(e).is(NodeKind::Cast) || cx.node(e).is(NodeKind::AddressOf) ||
         cx.node(e).is(NodeKind::Member) || cx.node(e).is(NodeKind::ToBase))
    e = cx.node(e).a;
  return cx.node(e).is(NodeKind::CompoundLiteral) && as<Variable>(cx.node(e).decl)->is_temporary;
}

static bool containsGiven(const Record &r, const MemberInits &inits) {
  return std::ranges::any_of(r.fields, [&](const Field *f) {
    return inits.find(f) || (f->is_anonymous && containsGiven(*f->type->record, inits));
  });
}

bool Classes::initializeFields(const Cx &cx, const Record &r, NodeId object, const MemberInits &inits, NodeId other,
                               bool is_move, SmallVector<NodeId> &out, SourceLoc loc) {
  const bool is_copy = other != NodeId::None;
  if (object == Bad)
    return false;
  bool has_given = false;
  bool has_choice = !r.is_union || containsGiven(r, inits);
  auto initialize = [&](const Field *f) {
    if (!f->name && !f->is_anonymous)
      return true;
    const QualType type = f->type;
    const MemberInits::Given *given = inits.find(f);
    if (r.is_union && !is_copy) {
      if (!given && !(f->is_anonymous && containsGiven(*type->record, inits)) && (has_choice || !hasValueInside(*f)))
        return true;
      has_choice = true;
    }
    const NodeId part = u.nodes.member(cx, object, f, loc);
    if (f->is_anonymous && !given && !is_copy)
      return initializeFields(cx, *type->record, part, inits, NodeId::None, false, out, loc);
    if (!given && (inits.has_error || inits.is_open))
      return true;
    NodeId value = NodeId::None;
    const SourceLoc at_loc = given ? given->loc : loc;
    if (r.is_union && given && std::exchange(has_given, true))
      return cx.failTo(at_loc, "initializing multiple members of union");
    auto name = [&] { return "'" + u.operators.nameOf(*f) + "'"; };
    if (given) {
      value = memberValue(cx, type, *given);
    } else if (is_copy) {
      NodeId from = u.nodes.member(cx, other, f, loc);
      // The object that a reference is, not what it refers to.
      if (type->isReference())
        from = u.init.referTo(cx, u.nodes.add(cx, NodeKind::Load, type, loc, from), loc);
      value = copyOfPart(cx, type, from, is_move, loc);
    } else if (hasInitializer(*f)) {
      value = u.decls.fieldInitializer(cx, as<FieldDecl>(const_cast<Field &>(*f)), loc);
    } else if (type->isReference()) {
      return cx.failTo(loc, "constructor for '" + u.print(r.type) +
                                "' must explicitly initialize the reference member " + name());
    } else if (!type->isArray() || sizeOf(type)) {
      value = u.init.initializeDefault(cx, type, loc);
      if (value != Bad && isTopConst(type) && !u.init.hasDefaultValue(cx, type))
        return cx.failTo(loc, "constructor for '" + u.print(r.type) + "' must explicitly initialize the const member " +
                                  name());
    }
    if (value != NodeId::None)
      value = u.init.fullExpression(cx, value);
    if (value == Bad || cx.failed())
      return false;
    if (type->isReference() && isAddressOfTemporary(cx, value))
      return cx.failTo(at_loc, "reference member " + name() +
                                   " binds to a temporary object whose lifetime would be shorter than the lifetime of "
                                   "the constructed object");
    if (value != NodeId::None)
      out.push_back(initializeStatement(cx, part, value, 0, at_loc));
    // An array without elements destroys nothing. The destructor of a union does not destroy variant members, but the
    // cleanup of a constructor does, [except.ctor]p3.
    const bool is_destroyed = sizeOf(type);
    if (is_destroyed && u.init.needsDestructor(type))
      out.push_back(destroyLater(cx, u.nodes.member(cx, object, f, loc), 0, at_loc));
    else if (is_destroyed && elementOf(type)->isRecord())
      useDestructor(cx, *elementOf(type)->record, at_loc, "field of type");
    return !cx.failed();
  };
  bool is_valid = true;
  for (const Field *f : r.fields)
    if (!initialize(f)) {
      is_valid = false;
      if (!goOn(cx))
        return false;
    }
  if (!is_valid)
    cx.errors->silence();
  return is_valid;
}

bool Classes::initializeMembers(const Cx &cx, Fn &f, std::span<const MemberInitTree> trees, SmallVector<NodeId> &out,
                                NodeId other, bool is_move) {
  Record &r = *f.parent;
  const SourceLoc loc = f.loc;
  if (as<Class>(r).is_open) {
    // It has no list of members and bases.
    SmallVector<NodeId> args;
    return std::ranges::all_of(trees, [&](const MemberInitTree &t) { return u.exprs.checkList(cx, t.args, args); });
  }
  MemberInits inits;
  inits.is_open = cx.env && cx.env->open;
  if (other == Bad || !findTargets(cx, r, trees, inits))
    return false;
  if (const MemberInits::Given *own = inits.find(&r)) {
    if (inits.given.size() != 1)
      return cx.failTo(own->loc, "an initializer for a delegating constructor must appear alone");
    Cx own_cx = cx;
    own_cx.initialized_base = &r;
    const NodeId value = memberValue(own_cx, r.type, *own, /*is_base=*/true);
    if (value == Bad)
      return false;
    if (value != NodeId::None && cx.node(value).is(NodeKind::Construct)) {
      const auto *next = as<Function>(cx.node(value).decl);
      u.delegates[&f] = next;
      // Another cycle that this one leads to was reported before.
      for (size_t i = 0; i != u.delegates.size() && next != &f; ++i) {
        const auto found = u.delegates.find(next);
        if (found == u.delegates.end())
          break;
        next = found->second;
      }
      if (next == &f)
        return cx.failTo(own->loc, "constructor for '" + u.print(r.type) + "' creates a delegation cycle");
    }
    const NodeId s = statement(cx, NodeKind::Initialize, own->loc, thisObject(cx, loc), value);
    cx.node(s).extra = OfDelegate;
    out.push_back(s);
    if (!r.has_trivial_destructor)
      out.push_back(destroyLater(cx, thisObject(cx, loc), OfDelegate, loc));
    return !cx.failed();
  }
  auto base_value = [&](const Cx &cx, const Record &b, bool is_virtual) -> NodeId {
    if (const MemberInits::Given *given = inits.find(&b))
      return memberValue(cx, b.type, *given, /*is_base=*/true);
    if (other != NodeId::None)
      return copyOfPart(cx, b.type, u.overloading.toPart(cx, other, b, is_virtual, loc), is_move, loc);
    if (Function *g = inheritedFor(f, b, is_virtual))
      return forwardToInherited(cx, f, *g, loc);
    return u.init.initializeDefault(cx, b.type, loc);
  };
  auto add_base = [&](const Record &b, unsigned flags) {
    if ((inits.has_error || inits.is_open) && !inits.find(&b))
      return true;
    const bool is_virtual = flags & OfVirtualBase;
    Body &body = cx.body();
    const size_t first_node = body.nodes.size();
    Cx base_cx = cx;
    base_cx.initialized_base = &b;
    NodeId value = base_value(base_cx, b, is_virtual);
    if (value != NodeId::None)
      value = u.init.fullExpression(base_cx, value);
    if (value == Bad || cx.failed())
      return false;
    // Its arguments may need the tables, for a virtual base or a call.
    if (r.is_dynamic && std::any_of(body.nodes.begin() + first_node, body.nodes.end(),
                                    [&](const Node &n) { return n.is(NodeKind::DeclRef) && n.decl == f.this_param; }))
      out.push_back(statement(cx, NodeKind::SetVPtrs, loc, thisObject(cx, loc)));
    const NodeId object = u.overloading.toPart(cx, thisObject(cx, loc), b, is_virtual, loc);
    if (value != NodeId::None)
      out.push_back(initializeStatement(cx, object, value, flags, loc));
    if (!cx.failed() && !b.has_trivial_destructor)
      out.push_back(destroyLater(cx, u.overloading.toPart(cx, thisObject(cx, loc), b, is_virtual, loc), flags, loc));
    else if (!cx.failed())
      useDestructor(cx, b, loc, "base class");
    return !cx.failed();
  };
  bool is_valid = !inits.has_error;
  auto add_or_go_on = [&](const Record &b, unsigned flags) {
    if (add_base(b, flags))
      return true;
    is_valid = false;
    return goOn(cx);
  };
  // No object is only of an abstract class: another constructor makes its virtual bases.
  if (!r.is_abstract)
    for (const VirtualBase &b : r.virtual_bases)
      if (!add_or_go_on(*b.record, OfVirtualBase | OfBase))
        return false;
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual && !add_or_go_on(*b.record, OfBase))
      return false;
  if (r.is_dynamic) {
    // The tables need them, but have __cxa_pure_virtual for pure ones.
    for (const Function *v : r.virtual_functions)
      if (v->parent == &r && !v->is_pure)
        u.operators.noteBody(cx, const_cast<Function &>(*v));
    out.push_back(statement(cx, NodeKind::SetVPtrs, loc, thisObject(cx, loc)));
  }
  if (r.is_union && other != NodeId::None) {
    // The bytes, whatever the member is.
    const NodeId object = thisObject(cx, loc);
    out.push_back(initializeStatement(cx, object, u.nodes.add(cx, NodeKind::Load, r.type, loc, other), 0, loc));
    return true;
  }
  is_valid &= initializeFields(cx, r, thisObject(cx, loc), inits, other, is_move, out, loc);
  if (!is_valid)
    cx.errors->silence();
  return is_valid;
}

// The argument that gives a parameter to another function. An object of a class is handed on, not copied.
NodeId Classes::forwardParameter(const Cx &cx, Variable &p, SourceLoc loc) {
  NodeId a = u.operators.nameVariable(cx, p, loc);
  if (a == Bad)
    return Bad;
  if (!p.type->isRecord())
    return p.type->isLValueReference() ? a : u.init.toXValue(cx, a, loc);
  a = u.nodes.add(cx, NodeKind::Load, p.type.unqualified(), loc, a);
  cx.node(a).extra = 1;
  return a;
}

// The parameters of an inherited constructor go to `g`, that of the base. Who calls `f` needs access to `g`.
NodeId Classes::forwardToInherited(const Cx &cx, Function &f, Function &g, SourceLoc loc) {
  SmallVector<NodeId> args;
  for (Variable *p : f.params)
    if (args.push_back(forwardParameter(cx, *p, loc)); args.back() == Bad)
      return Bad;
  Cx inside = cx;
  inside.access_class = g.parent;
  return u.init.constructWith(inside, g, g.parent->type, args, loc);
}

//===----------------------------------------------------------------------===//
// Destructors
//===----------------------------------------------------------------------===//

// Whether neither the body of the destructor nor those of fields and, unless it is `r` itself, of bases do anything.
bool Classes::isDestructorEmpty(const Record &r, bool is_field) const {
  if (r.has_trivial_destructor)
    return true;
  const auto &d = as<Fn>(*r.destructor);
  if (!d.is_defaulted) {
    u.readDefinitions(d.tree);
    const FunctionTree *tree = d.tree && d.tree->definition ? d.tree->definition : d.tree;
    if (!tree || !tree->is_definition || tree->has_function_try)
      return false;
    if (tree->body) {
      if (tree->body->kind != StmtKind::Block || !tree->body->list.empty())
        return false;
    } else {
      const uint32_t brace = tree->base + tree->body_token;
      if (!tree->body_token || !u.tokens[brace].is(Tok::LBrace) || u.tokens[brace].match != brace + 1)
        return false;
    }
  }
  auto is_empty = [&](const auto &b) { return isDestructorEmpty(*b.record, true); };
  return std::ranges::all_of(r.fields,
                             [&](const Field *f) {
                               const QualType type = elementOf(f->type);
                               return !type->isRecord() || isDestructorEmpty(*type->record, true);
                             }) &&
         (!is_field || (std::ranges::all_of(r.bases, [&](const BaseClass &b) { return b.is_virtual || is_empty(b); }) &&
                        std::ranges::all_of(r.virtual_bases, is_empty)));
}

bool Classes::destroyMembers(const Cx &cx, Fn &f, SmallVector<NodeId> &out) {
  const Record &r = *f.parent;
  const SourceLoc loc = f.loc;
  if (as<Class>(r).is_open)
    return true;
  if (f.is_virtual && !f.deallocate()) {
    unsigned flags = 0;
    Function *const deallocate = u.operators.findDelete(cx, r.type, false, false, flags, loc);
    f.setDeallocate(deallocate, flags, u.arena);
    if (cx.failed())
      return false;
  }
  // Code that does not exist cannot call a virtual function.
  if (r.is_dynamic && !r.is_final && !isDestructorEmpty(r, false))
    out.push_back(statement(cx, NodeKind::SetVPtrs, loc, thisObject(cx, loc)));
  // No object is only of an abstract class: another destructor destroys its virtual bases.
  // A destructor that does nothing is potentially invoked too, [class.dtor], so its access is checked.
  for (const VirtualBase &b : r.virtual_bases) {
    if (r.is_abstract)
      break;
    if (b.record->has_trivial_destructor)
      useDestructor(cx, *b.record, loc, "inherited virtual base class");
    else
      out.push_back(destroyLater(cx, u.overloading.toPart(cx, thisObject(cx, loc), *b.record, true, loc),
                                 OfVirtualBase | OfBase, loc));
  }
  for (const BaseClass &b : r.bases) {
    if (b.is_virtual)
      continue;
    if (b.record->has_trivial_destructor)
      useDestructor(cx, *b.record, loc, "base class");
    else
      out.push_back(
          destroyLater(cx, u.overloading.toPart(cx, thisObject(cx, loc), *b.record, false, loc), OfBase, loc));
  }
  if (!r.is_union)
    for (const Field *field : r.fields) {
      if (!sizeOf(field->type) || (field->is_anonymous && field->type->record->is_union))
        continue;
      if (u.init.needsDestructor(field->type))
        out.push_back(destroyLater(cx, u.nodes.member(cx, thisObject(cx, loc), field, loc), 0, loc));
      else if (elementOf(field->type)->isRecord())
        useDestructor(cx, *elementOf(field->type)->record, loc, "field of type");
    }
  return !cx.failed();
}

//===----------------------------------------------------------------------===//
// Assignments and comparisons
//===----------------------------------------------------------------------===//

// Assigns each part of the other object to the same one of this.
bool Classes::assignMembers(const Cx &cx, Fn &f, SmallVector<NodeId> &out) {
  const Record &r = *f.parent;
  const SourceLoc loc = f.loc;
  const bool is_move = f.special == SpecialMember::MoveAssignment;
  auto from = [&] { return u.operators.nameVariable(cx, *f.params[sourceIndex(f)], loc); };
  auto assign_bytes = [&](NodeId to, NodeId value) {
    const QualType type = cx.typeOf(to);
    const NodeId bytes = u.nodes.add(cx, NodeKind::Load, u.types.unqualified(type), loc, value);
    const NodeId n = u.nodes.add(cx, NodeKind::Assign, type, loc, to, bytes);
    cx.node(n).flags |= Node::LValue;
    return n;
  };
  auto assign_part = [&](auto &self, const Cx &cx, NodeId to, NodeId value) -> NodeId {
    if (to == Bad || value == Bad)
      return Bad;
    const QualType type = cx.typeOf(to);
    if (type->isArray()) {
      const QualType element = elementOf(type);
      if (!element->isRecord() || element->record->is_trivially_copyable)
        return assign_bytes(to, value);
      const NodeId index = u.nodes.opaque(cx, u.types.get(TypeKind::Long), loc);
      auto part = [&](NodeId array) {
        const QualType pointer =
            u.types.pointerTo(u.types.qualified(cx.typeOf(array).element(), cx.typeOf(array).quals()));
        const NodeId first = u.nodes.rvalue(cx, array);
        return u.nodes.dereference(cx, u.nodes.add(cx, NodeKind::PointerAdd, pointer, loc, first, index), loc);
      };
      const NodeId a = part(to), b = part(value);
      const NodeId each = self(self, cx, a, b);
      if (each == Bad)
        return Bad;
      const NodeId fill =
          u.nodes.add(cx, NodeKind::Fill, u.types.unqualified(type), loc, u.nodes.toVoid(cx, each), index);
      return u.nodes.add(cx, NodeKind::Cast, u.types.voidType(), loc, fill);
    }
    if (is_move)
      value = u.init.toXValue(cx, value, loc);
    return u.operators.assignCXX(cx, to, value, loc);
  };
  // False after an error.
  auto add = [&](NodeId assignment) {
    if (assignment != Bad)
      out.push_back(u.nodes.toVoid(cx, assignment));
    return !cx.failed();
  };
  if (r.is_union) {
    const NodeId to = thisObject(cx, loc);
    add(assign_bytes(to, from()));
  } else {
    Cx base_cx = cx;
    base_cx.is_base_assignment = true;
    for (const BaseClass &b : r.bases) {
      const NodeId to = u.overloading.toPart(cx, thisObject(cx, loc), *b.record, b.is_virtual, loc);
      const NodeId value = u.overloading.toPart(cx, from(), *b.record, b.is_virtual, loc);
      if (!add(assign_part(assign_part, base_cx, to, value)))
        return false;
    }
    for (const Field *field : r.fields) {
      if (!field->name && !field->is_anonymous)
        continue;
      const NodeId to = u.nodes.member(cx, thisObject(cx, loc), field, loc);
      const NodeId value = u.nodes.member(cx, from(), field, loc);
      if (!add(assign_part(assign_part, cx, to, value)))
        return false;
    }
  }
  const NodeId result = u.init.bindReference(cx, f.type.element(), thisObject(cx, loc), loc);
  if (result == Bad)
    return false;
  out.push_back(statement(cx, NodeKind::Return, loc, result));
  return true;
}

bool Classes::isDefaultedComparison(const Function &f) {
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

std::string Classes::kindOfComparison(const Function &f) {
  return f.op == Tok::EqualEqual || f.op == Tok::ExclaimEqual ? "equality comparison operator"
         : f.op == Tok::Spaceship                             ? "three-way comparison operator"
                                                              : "relational comparison operator";
}

// [class.compare.default]: a defaulted comparison is a member or friend that takes two objects of the class.
void Classes::checkDefaultedComparison(const Cx &cx, const Function &f, SourceLoc loc) {
  const std::string kind = kindOfComparison(f);
  const std::span<const QualType> params = f.type->params;
  const bool is_member = f.parent && !f.is_static_member;
  auto fail = [&](const std::string &message) { cx.fail(loc, message); };
  if (f.parent && f.is_static_member && !f.hasExplicitObject())
    return fail("overloaded '" + u.operators.nameOf(f) + "' cannot be a static member function");
  if (params.size() != (is_member ? 1 : 2) || f.type->is_variadic)
    return fail("defaulted " + kind + " has the wrong number of parameters");
  auto class_of = [](QualType p) -> const Record * {
    const QualType object = p->isReference() ? p.element() : p;
    return object->isRecord() ? object->record : nullptr;
  };
  // A friend that is defaulted in its class.
  const FunctionTree *const tree = as<Fn>(f).tree;
  const bool is_friend = tree && tree->specifiers && tree->specifiers->is_friend && !tree->qualified();
  const Record *const own = f.parent                       ? f.parent
                            : is_friend && cx.access_class ? cx.access_class
                            : is_friend && tree->owner     ? u.lookup.classOfTree(cx, *tree->owner)
                                                           : class_of(params[0]);
  const QualType result = f.type.element();
  auto check_result = [&] {
    if (f.op == Tok::Spaceship ? u.init.containsAuto(result) && result != u.types.get(TypeKind::Auto)
                               : !result->isBool() || result.quals())
      fail((f.op == Tok::Spaceship ? "deduced return type for defaulted " : "return type for defaulted ") + kind +
           " must be '" + (f.op == Tok::Spaceship ? "auto" : "bool") + "', not '" + u.print(result) + "'");
  };
  // The instances are checked.
  if ((own && as<Class>(own)->is_open) || params[0]->is_dependent || params.back()->is_dependent)
    return result->is_dependent ? void() : check_result();
  auto is_valid = [&](QualType p) {
    if (!own || class_of(p) != own)
      return false;
    return p->isReference() ? p->isLValueReference() && p.element().quals() == QualType::Const : !is_member;
  };
  if (!f.parent && !u.overloading.isSame(params[0].unqualified(), params[1].unqualified()))
    return fail("parameters for defaulted " + kind + " must have the same type (found '" + u.print(params[0]) +
                "' vs '" + u.print(params[1]) + "')");
  if (!is_valid(params.back())) {
    const std::string expected = own ? u.print(own->type) : "";
    return fail("invalid parameter type for " + std::string(own ? "" : "non-member ") + "defaulted " + kind +
                "; found '" + u.print(params.back()) + "', expected " +
                (own ? "'const " + expected + " &'" + (is_member ? "" : " or '" + expected + "'")
                     : "class or reference to a constant class"));
  }
  if (is_member) {
    if (f.type->ref_qualifier == 2)
      return fail("ref-qualifier '&&' is not allowed on a defaulted comparison operator");
    if (f.type->method_quals & QualType::Volatile)
      return fail("defaulted comparison function must not be volatile");
    if (!(f.type->method_quals & QualType::Const))
      return fail("defaulted member " + kind + " must be const-qualified");
  } else if (!f.parent && !is_friend) {
    u.decls.complete(as<Class>(const_cast<Record &>(*own)));
    const auto [first, last] = u.friend_owners.equal_range(&f);
    if (std::none_of(first, last, [&](const auto &p) { return p.second == own; }))
      return fail(kind + " is not a friend of '" + u.print(own->type) + "'");
  }
  check_result();
}

bool Classes::comparesMembers(Function &f, const Cx *use) {
  if (f.is_body_parsed || f.function_kind != FunctionKind::Operator)
    return true;
  Errors errors(u);
  if (!synthesizeBody(as<Fn>(f), &errors, use))
    f.is_deleted = true;
  return !f.is_deleted;
}

// The body of a comparison with "= default".
bool Classes::compareMembers(const Cx &outer, Fn &f, SmallVector<NodeId> &statements) {
  // Only the types of the parts find operators that are declared later.
  Cx cx = outer;
  const FunctionTree *const t = f.tree && f.tree->definition ? f.tree->definition : f.tree;
  if (const uint32_t order = t ? t->order : f.order)
    cx.order = order;
  const SourceLoc loc = f.loc;
  const Record *r = f.parent;
  if (!r) {
    const QualType p = f.type->params[0];
    r = (p->isReference() ? p.element() : p)->record;
  }
  auto a = [&] { return f.this_param ? thisObject(cx, loc) : u.operators.nameVariable(cx, *f.params[0], loc); };
  auto b = [&] { return u.operators.nameVariable(cx, *f.params.back(), loc); };
  auto compare = [&](Tok op, NodeId x, NodeId y) { return u.operators.binaryOperator(cx, op, x, y, loc); };
  auto compare_as_bool = [&](Tok op, NodeId x, NodeId y) { return u.init.contextualBool(cx, compare(op, x, y)); };
  auto zero = [&] { return u.nodes.literal(cx, 0, u.types.intType(), loc); };
  // A return statement; false after an error.
  auto add_result = [&](NodeId value) {
    if (value != Bad)
      value = u.init.convertCopy(cx, f.type.element(), value, "returning", loc);
    if (value == Bad || (f.type.element()->isRecord() && !useDestructor(cx, *f.type.element()->record, loc)))
      return false;
    statements.push_back(statement(cx, NodeKind::Return, loc, u.init.fullExpression(cx, value)));
    return !cx.failed();
  };
  if (f.op != Tok::EqualEqual && f.op != Tok::Spaceship) {
    // [class.compare.secondary]: it is deleted unless "x < y" chooses a rewritten candidate, as (x <=> y) < 0.
    NodeId args[] = {a(), b()};
    bool is_rewritten = false;
    const NodeId value = u.overloading.overloadedOperator(cx, f.op, args, loc, false, true, &is_rewritten);
    return is_rewritten ? add_result(value) : !cx.failed() && cx.failTo(loc, "no rewritten operator to compare with");
  }
  // Each pair of parts, elements of arrays one by one.
  std::vector<std::pair<NodeId, NodeId>> parts;
  auto add_part = [&](auto &self, NodeId x, NodeId y) -> void {
    if (x == Bad || y == Bad)
      return;
    if (!cx.typeOf(x)->isArray()) {
      parts.push_back({x, y});
      return;
    }
    for (uint64_t i = 0; i != cx.typeOf(x)->count && !cx.failed(); ++i) {
      const NodeId x_part = u.nodes.subscript(cx, x, u.nodes.constant(cx, i, u.types.sizeType(), loc), loc);
      const NodeId y_part = u.nodes.subscript(cx, y, u.nodes.constant(cx, i, u.types.sizeType(), loc), loc);
      self(self, x_part, y_part);
    }
  };
  for (const BaseClass &base : r->bases) {
    const NodeId x = u.overloading.toPart(cx, a(), *base.record, base.is_virtual, loc);
    parts.push_back({x, u.overloading.toPart(cx, b(), *base.record, base.is_virtual, loc)});
  }
  // [class.compare.default]/2: it is deleted for a class with references or variant members.
  auto add_fields = [&](auto &self, const Record &of, NodeId x, NodeId y) -> void {
    for (const Field *field : of.fields) {
      const bool is_anonymous = !field->name && field->type->isRecord();
      if (cx.failed() || (!field->name && !is_anonymous))
        continue;
      if (of.is_union || field->type->isReference()) {
        cx.fail(loc,
                "class '" + u.print(r->type) + "' has " + (of.is_union ? "variant members" : "a reference member"));
        return;
      }
      const NodeId x_part = u.operators.memberOf(cx, x, *field, loc), y_part = u.operators.memberOf(cx, y, *field, loc);
      if (is_anonymous)
        self(self, *field->type->record, x_part, y_part);
      else
        add_part(add_part, x_part, y_part);
    }
  };
  add_fields(add_fields, *r, a(), b());
  if (cx.failed())
    return false;
  if (f.op == Tok::EqualEqual) {
    NodeId all = NodeId::None;
    for (auto [x, y] : parts) {
      const NodeId equal = compare_as_bool(Tok::EqualEqual, x, y);
      if (equal == Bad)
        return false;
      all = all == NodeId::None ? equal : u.nodes.logical(cx, NodeKind::LogicalAnd, all, equal, loc);
    }
    if (all == NodeId::None)
      all = u.nodes.constant(cx, 1, u.types.get(TypeKind::Bool), loc);
    statements.push_back(statement(cx, NodeKind::Return, loc, all));
    return !cx.failed();
  }
  QualType result = f.type.element();
  const bool is_deduced = u.init.containsAuto(result);
  if (is_deduced) {
    // The weakest of the parts.
    int weakest = 0;
    for (auto [x, y] : parts) {
      const NodeId order = compare(Tok::Spaceship, x, y);
      if (order == Bad)
        return false;
      const QualType type = cx.typeOf(order);
      const std::string_view name = type->isRecord() && type->record->name ? type->record->name->name : "";
      weakest = std::max(weakest, name == "strong_ordering"    ? 0
                                  : name == "weak_ordering"    ? 1
                                  : name == "partial_ordering" ? 2
                                                               : 3);
    }
    if (weakest == 3)
      return cx.failTo(loc, "defaulted '<=>' of parts whose comparison has no ordering type");
    result = u.operators.orderingType(cx,
                                      weakest == 0   ? "strong_ordering"
                                      : weakest == 1 ? "weak_ordering"
                                                     : "partial_ordering",
                                      loc);
    if (!result)
      return false;
    setResultType(f, result);
  }
  // A static member of an ordering type, or null.
  auto constant_of = [&](QualType type, std::string_view name) -> Variable * {
    Lookup::Found found;
    if (type->isRecord())
      u.lookup.ownMembers(as<Class>(*type->record), u.lookup.special(name), found);
    return !found.empty() && found[0]->kind == DeclKind::Variable ? as<Variable>(found[0]) : nullptr;
  };
  auto return_variable = [&](const Variable &v) {
    const NodeId value = u.init.convertCopy(cx, result, u.operators.nameVariable(cx, v, loc), "returning", loc);
    return value == Bad ? Bad : statement(cx, NodeKind::Return, loc, value);
  };
  auto return_constant = [&](std::string_view name) {
    const Variable *v = constant_of(result, name);
    return v ? return_variable(*v) : cx.fail(loc, "invalid result type of a defaulted '<=>'");
  };
  // Adds "if (condition) then"; false after an error.
  auto add_if = [&](SmallVector<NodeId> &out, NodeId condition, auto then) {
    const NodeId body = condition == Bad ? Bad : then();
    if (body != Bad)
      out.push_back(statement(cx, NodeKind::If, loc, condition, body));
    return body != Bad;
  };
  for (auto [x, y] : parts) {
    SmallVector<NodeId> inner;
    if (!is_deduced && !u.operators.hasOperator(cx, Tok::Spaceship, x, y)) {
      // [class.spaceship]: by way of == and <.
      const NodeId equal = cx.failed() ? Bad : compare_as_bool(Tok::EqualEqual, x, y);
      const NodeId less = equal == Bad ? Bad : compare_as_bool(Tok::Less, x, y);
      if (!add_if(inner, less, [&] { return return_constant("less"); }))
        return false;
      const bool is_partial = constant_of(result, "unordered");
      if (is_partial && !add_if(inner, compare_as_bool(Tok::Less, y, x), [&] { return return_constant("greater"); }))
        return false;
      inner.push_back(return_constant(is_partial ? "unordered" : "greater"));
      if (inner.back() == Bad)
        return false;
      const NodeId differs = u.operators.unaryCXX(cx, Tok::Exclaim, equal, loc);
      if (!add_if(statements, differs, [&] { return block(cx, inner, 0, loc); }))
        return false;
      continue;
    }
    NodeId order = compare(Tok::Spaceship, x, y);
    if (order != Bad)
      order = u.operators.staticCast(cx, order, result, loc, false);
    if (order == Bad)
      return false;
    Var *v = u.init.createLocal(cx, result, nullptr, loc);
    v->function = &f;
    v->typed = v->initialized = State::Known;
    Cx init_cx = cx;
    init_cx.initialized_variable = v;
    order = u.init.initialize(init_cx, result, order, InitKind::Copy, loc);
    if (order == Bad)
      return false;
    if (order != NodeId::None)
      order = u.init.fullExpression(init_cx, order);
    inner.push_back(statement(cx, NodeKind::Declare, loc, order));
    cx.node(inner.back()).decl = v;
    const NodeId variable = u.nodes.reference(cx, v, loc);
    if (!add_if(inner, compare_as_bool(Tok::ExclaimEqual, variable, zero()), [&] { return return_variable(*v); }))
      return false;
    statements.push_back(block(cx, inner, 0, loc));
  }
  const std::string_view name = result->isRecord() && result->record->name ? result->record->name->name : "";
  if (name == "strong_ordering" || name == "weak_ordering" || name == "partial_ordering") {
    statements.push_back(return_constant(name == "strong_ordering" ? "equal" : "equivalent"));
    return !cx.failed();
  }
  const QualType strong = u.operators.orderingType(cx, "strong_ordering", loc);
  const Variable *equal = strong ? constant_of(strong, "equal") : nullptr;
  if (!equal)
    return cx.failTo(loc, "invalid result type of a defaulted '<=>'");
  const NodeId value = u.operators.nameVariable(cx, *equal, loc);
  return value != Bad && add_result(u.operators.staticCast(cx, value, result, loc, false));
}

//===----------------------------------------------------------------------===//
// Bodies
//===----------------------------------------------------------------------===//

bool Classes::synthesizeBody(Fn &f, Errors *errors, const Cx *use) {
  if (f.parent && !u.decls.complete(as<Class>(*f.parent)))
    return false;
  f.is_body_parsed = f.is_body_pending = true;
  f.checked = State::InProgress;
  createThis(f);
  u.decls.makeParameters(f);
  auto body = std::make_unique<Body>();
  BodyState state{*body, &f};
  state.result_pattern = u.types.voidType();
  Cx cx = u.decls.contextOf(f, state, errors ? *errors : u.loud);
  if (use)
    cx.order_of_use = use->is_instance ? ~0u : std::max(use->order, use->order_of_use);
  if (body->scopes.empty())
    body->scopes.push({0, 0});
  f.end_loc = f.body_loc = f.loc;
  const bool is_move = f.special == SpecialMember::MoveConstructor;
  const bool is_copy = (is_move || f.special == SpecialMember::CopyConstructor) && !f.inherited();
  SmallVector<NodeId> statements;
  if (f.tree && f.tree->type)
    u.stmts.limitExceptions(cx, *f.tree->type->function);
  if (f.is_deleted)
    cx.fail(f.loc, "attempt to use a deleted function");
  else if (f.function_kind == FunctionKind::Destructor)
    destroyMembers(cx, f, statements);
  else if (f.function_kind == FunctionKind::Constructor)
    initializeMembers(cx, f, {}, statements, is_copy ? u.operators.nameVariable(cx, *f.params[0], f.loc) : NodeId::None,
                      is_move);
  else if (f.special == SpecialMember::CopyAssignment || f.special == SpecialMember::MoveAssignment)
    assignMembers(cx, f, statements);
  else if (f.parent && f.parent->is_lambda)
    u.lambdas.synthesize(cx, f, statements);
  else if (checkDefaultedComparison(cx, f, f.loc); !cx.failed())
    compareMembers(cx, f, statements);
  f.is_body_pending = false;
  f.checked = cx.failed() ? State::Failed : State::Known;
  if (cx.failed())
    return false;
  body->root = block(cx, statements, 0, f.loc);
  u.setBody(f, std::move(body));
  return true;
}

void Classes::finishFunction(const Cx &cx, Function &f) {
  if (!cx.is_discarded && u.init.containsAuto(f.type.element())) {
    const QualType pattern = f.type.element();
    const FunctionTree *const tree = as<Fn>(f).tree;
    const bool has_error = tree && (tree->definition ? tree->definition : tree)->has_error;
    setResultType(f, u.types.get(has_error ? TypeKind::Dependent : TypeKind::Void));
    if (!has_error && !cx.failed() && !pattern->isAuto())
      cx.fail(f.loc, "cannot deduce return type '" + u.print(pattern) + "' for function with no return statements");
    else if (!has_error && tree && tree->type)
      u.init.checkDeduced(cx, tree->type->element, u.types.voidType());
  }
  const OwnedVec<hir::Scope> &scopes = cx.body().scopes;
  auto is_inside = [&](uint32_t s, uint32_t outer) {
    while (scopes[s].depth > scopes[outer].depth)
      s = scopes[s].parent;
    return s == outer;
  };
  // While the variable lives, nothing else is returned. The variable of a handler is not elided by
  // [class.copy.elision]/1.
  for (const BodyState::Returned &r : cx.state->returned) {
    const Variable *v = r.variable;
    if (v && std::ranges::find(cx.body().handlers, v, &HandlerInfo::variable) == cx.body().handlers.end() &&
        std::ranges::all_of(cx.state->returned, [&](const BodyState::Returned &other) {
          return other.variable == v || uint32_t(other.statement) < v->first_node ||
                 !is_inside(other.scope, v->local_scope);
        })) {
      const_cast<Variable *>(v)->is_result = true;
      cx.node(r.statement).extra = ReturnInPlace;
    }
  }
}
} // namespace lamvil::front
