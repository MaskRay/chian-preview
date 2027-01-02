//===- Calls.cpp - Functions, calls, new and delete, exceptions -----------===//
#include "Front/References.h"

namespace lamvil::front {
static Class &classOf(const Record &r) { return const_cast<Class &>(as<Class>(r)); }
static bool anyBad(std::span<const NodeId> list) { return std::ranges::find(list, Bad) != list.end(); }

//===----------------------------------------------------------------------===//
// Functions as values
//===----------------------------------------------------------------------===//

NodeId Operators::failDeleted(const Cx &cx, const Function &f, SourceLoc loc) {
  const Notes notes = u.classes.explainDeleted(cx, f);
  reportDeleted(cx, f, loc);
  return u.addNotes(notes), Bad;
}

NodeId Operators::reportDeleted(const Cx &cx, const Function &f, SourceLoc loc) {
  const std::string type = f.parent ? "'" + u.print(f.parent->type) + "'" : "";
  const bool is_implicit = f.is_implicit || f.is_defaulted;
  if (f.inherited() && !f.inherited()->is_deleted)
    return cx.fail(loc, "constructor inherited by " + type + " from base class '" +
                            u.print(f.inherited()->parent->type) + "' is implicitly deleted");
  if (f.function_kind == FunctionKind::Constructor) {
    const char *const what = f.special == SpecialMember::DefaultConstructor ? "default "
                             : f.special == SpecialMember::CopyConstructor  ? "copy "
                             : f.special == SpecialMember::MoveConstructor  ? "move "
                                                                            : "";
    return cx.follow(loc,
                     "call to " + (is_implicit ? "implicitly-deleted " + std::string(what) : "deleted ") +
                         "constructor of " + type,
                     {type});
  }
  if (is_implicit && (f.special == SpecialMember::CopyAssignment || f.special == SpecialMember::MoveAssignment))
    return cx.fail(loc, "object of type " + type + " cannot be assigned because its " +
                            (f.special == SpecialMember::CopyAssignment ? "copy" : "move") +
                            " assignment operator is implicitly deleted");
  if (f.function_kind == FunctionKind::Conversion)
    return cx.fail(loc, "conversion function from " + type + " to '" + u.print(f.type.element()) +
                            "' invokes a deleted function");
  if (f.function_kind == FunctionKind::Operator && f.op == Tok::LParen)
    return cx.follow(loc, "call to deleted function call operator in type " + type, {type});
  if (f.function_kind == FunctionKind::Operator && f.op == Tok::Delete)
    return cx.fail(loc, "attempt to use a deleted function");
  if (f.is_defaulted && f.function_kind == FunctionKind::Operator && u.classes.isDefaultedComparison(f)) {
    const QualType p = f.type->params[0], object = p->isReference() ? p.element() : p;
    return cx.fail(loc, "object of type '" + u.print(object.unqualified()) + "' cannot be compared because its '" +
                            nameOf(f) + "' is implicitly deleted");
  }
  if (f.function_kind == FunctionKind::Operator && f.op != Tok::New)
    return cx.fail(loc, "overload resolution selected deleted operator '" + nameOf(f).substr(8) + "'");
  return cx.follow(loc, "call to deleted function '" + nameOf(f) + "'", {nameOf(f)});
}

void Operators::noteBody(const Cx &cx, Function &f) {
  auto &fn = as<Fn>(f);
  if (!fn.is_noted && fn.env && !cx.is_unevaluated && !cx.is_discarded && fn.checked == State::Unknown &&
      !fn.is_defaulted && !cx.errors->isQuiet())
    fn.is_noted = true, u.unchecked.push(&fn);
}

bool Operators::noteUse(const Cx &cx, Function &f, SourceLoc loc, const Record *naming, const Record *object) {
  auto &fn = as<Fn>(f);
  auto invalid = [&] { return cx.followTo(loc, "the declaration of function '" + nameOf(f) + "' is invalid"); };
  if (!fn.request.loc)
    u.setRequest(fn.request, loc);
  if (u.references)
    u.references->choose(cx, loc, f);
  if (fn.tree && !u.decls.typed(fn))
    return invalid();
  if (f.parent && Classes::isSpecialized(*f.parent))
    return cx.followTo(loc, "no member named '" + nameOf(f) + "' in '" + u.print(f.parent->type) + "'",
                       {nameOf(f), f.parent->type}, /*is_lookup=*/true);
  if (f.is_deleted || (f.is_defaulted && f.special == SpecialMember::None && !u.classes.comparesMembers(f, &cx))) {
    failDeleted(cx, f, loc);
    return false;
  }
  if (f.has_deduced_result && u.init.containsAuto(f.type.element()) && !u.decls.result(fn, cx, loc))
    return invalid();
  if (f.inherited() && !u.classes.checkInherited(cx, f, loc))
    return false;
  if (!cx.is_unevaluated) {
    // [basic.def.odr]: only a qualified call uses the body of a pure virtual function.
    if (!f.is_pure)
      noteBody(cx, fn);
    // The lowering wants to know.
    u.decls.isNoexcept(f);
  }
  return checkAccess(cx, f, loc, naming, object);
}

NodeId Operators::addressOfFunction(const Cx &cx, Function &f, unsigned flags, SourceLoc loc, const Record *naming) {
  if (f.is_deleted)
    return cx.fail(loc, "attempt to use a deleted function");
  if (f.function_kind == FunctionKind::Destructor)
    return cx.fail(loc, "taking the address of a destructor");
  // [class.protected]: &A::f in a class derived from A has to name that class.
  if (!noteUse(cx, f, loc, naming, flags & Qualified ? naming : nullptr))
    return Bad;
  // Its type has the answer.
  u.decls.isNoexcept(f);
  if (f.parent && !f.is_static_member) {
    if ((flags & (AddressTaken | Qualified)) != (AddressTaken | Qualified) || (flags & Parenthesized))
      return cx.fail(loc, "reference to non-static member function must be called");
    return memberConstant(cx, f, loc);
  }
  return u.nodes.add(cx, NodeKind::Decay, u.types.pointerTo(f.type), loc, u.nodes.reference(cx, &f, loc));
}

NodeId Operators::addressOfFunction(const Cx &cx, Function &f, NodeId set, SourceLoc loc) {
  const Node n = cx.node(set);
  const NodeId address = addressOfFunction(cx, f, n.extra, loc, u.overloading.overloadsOf(cx, set).naming);
  return evaluateObject(cx, n.extra & ImplicitObject ? NodeId::None : n.a, address, loc);
}

NodeId Operators::functionValue(const Cx &cx, Function &f, NodeId set, SourceLoc loc) {
  if (cx.node(set).extra & AddressTaken)
    return addressOfFunction(cx, f, set, loc);
  const Record *const naming = u.overloading.overloadsOf(cx, set).naming;
  if (f.is_deleted)
    return cx.fail(loc, "attempt to use a deleted function");
  if (!noteUse(cx, f, loc, naming))
    return Bad;
  u.decls.isNoexcept(f);
  if (f.parent && (!f.is_static_member || f.hasExplicitObject()))
    return cx.fail(loc, "reference to non-static member function must be called");
  const Node n = cx.node(set);
  const NodeId function = u.nodes.reference(cx, &f, loc);
  if (n.a == NodeId::None || n.extra & ImplicitObject)
    return function;
  const NodeId pointer = evaluateObject(cx, n.a, u.nodes.rvalue(cx, function), loc);
  return cx.node(pointer).is(NodeKind::Comma) ? u.nodes.dereference(cx, pointer, loc) : function;
}

// Nothing has the name, and it is not called with arguments whose types know it.
static NodeId failUndeclared(const Cx &cx, const Overloads &o, SourceLoc loc) {
  const std::string name(o.name && o.name->id ? o.name->id->name : "");
  if (name.starts_with("__builtin") || name.starts_with("__is_"))
    return cx.unsupported(loc, "'" + name + "'");
  return cx.fail(loc, "use of undeclared identifier '" + name + "'");
}

NodeId Operators::resolveName(const Cx &cx, NodeId e) {
  if (e == Bad)
    return Bad;
  const Node n = cx.node(e);
  if (n.is(NodeKind::MemberAccess) && n.type->isFunction())
    return cx.fail(n.loc, "reference to non-static member function must be called");
  if (!n.is(NodeKind::OverloadSet))
    return e;
  if (const Overloads &o = u.overloads[uint32_t(n.b)]; o.decls.empty())
    return failUndeclared(cx, o, n.loc);
  if (Function *f = u.overloading.onlyFunction(cx, e))
    return functionValue(cx, *f, e, n.loc);
  return cx.failed() ? Bad
                     : cx.fail(n.loc, "reference to overloaded function could not be resolved; did you mean to call "
                                      "it?");
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

NodeId Operators::finishCall(const Cx &cx, NodeId callee, QualType type, std::span<const NodeId> args, SourceLoc loc) {
  if (callee == Bad || anyBad(args))
    return Bad;
  const QualType result = type.element();
  if (!result->isVoid() && !result->isReference() && !cx.is_decltype_operand &&
      !u.nodes.requireCompleteResult(cx, callee, result, loc))
    return Bad;
  if (result->isRecord() && !cx.is_decltype_operand)
    u.decls.complete(classOf(*result->record));
  const NodeId r = u.nodes.callNode(cx, callee, result, args, loc);
  if (r == Bad)
    return Bad;
  if (result->isRecord())
    cx.node(r).type = result;
  return result->isReference() ? u.init.referTo(cx, r, loc) : r;
}

// [expr.const]: a lambda or an instance of a constexpr function, which becomes consteval if a call in it has to be.
bool Operators::isEscalating(const Fn &f) const {
  return f.is_constexpr && !f.is_consteval && f.tree && u.since(LangOptions::CXX20) &&
         (f.tree->is_templated || (f.parent && f.parent->is_lambda));
}

bool Operators::isImmediateCall(const Cx &cx, Function &callee) {
  auto &f = as<Fn>(callee);
  if (cx.is_unevaluated || cx.is_immediate || (cx.function() && cx.function()->is_consteval))
    return false;
  if (isEscalating(f) && f.tree->definition) {
    u.readBody(*f.tree->definition);
    if (f.tree->definition->names_consteval)
      u.decls.checkBody(f);
  }
  return f.is_consteval;
}

NodeId Operators::buildCall(const Cx &cx, Function &f, NodeId object, std::span<const NodeId> args, SourceLoc loc,
                            bool is_qualified, const Record *naming) {
  if (object == Bad || anyBad(args))
    return Bad;
  const Record *const of = object != NodeId::None ? cx.typeOf(object)->record : nullptr;
  const Record *const whole = of ? cx.typeOf(Overloading::writtenObject(cx, object))->record : nullptr;
  if (!naming || !is_qualified)
    naming = of ? of : naming;
  if (!noteUse(cx, f, loc, naming, whole) || (of && of != naming && !f.is_static_member &&
                                              isDerivedFrom(*of, *naming) && !checkBaseAccess(cx, *of, *naming, loc)))
    return Bad;
  if (f.is_pure && is_qualified)
    noteBody(cx, f);
  if (object != NodeId::None && f.hasExplicitObject())
    return callMember(cx, f, object, args, loc);
  SmallVector<NodeId> converted;
  NodeId callee = NodeId::None;
  const bool has_this = f.parent && !f.is_static_member && f.function_kind != FunctionKind::Constructor;
  if (has_this) {
    // It can be of a base of the class with open parameters.
    if (object == NodeId::None && isInOpenClass(cx.function()))
      return u.nodes.open(cx, loc);
    if (object == NodeId::None)
      return cx.follow(loc, "call to non-static member function '" + nameOf(f) + "' without an object argument",
                       {nameOf(f)});
    if (!cx.node(object).isLValue())
      object = u.init.materialize(cx, object, loc);
    if (object == Bad)
      return Bad;
    // The dynamic type of an object that is named is known.
    const Node o = cx.node(object);
    bool is_known = o.is(NodeKind::CompoundLiteral) || (o.is(NodeKind::DeclRef) && o.type->isRecord()) || f.is_final ||
                    f.parent->is_final;
    // A using-declaration can name one that another overrides.
    if (f.is_virtual && is_known && o.type->record != f.parent)
      is_known = u.classes.overriderIn(*o.type->record, f) == &f;
    if (cx.typeOf(object)->record != f.parent)
      object = u.overloading.toBase(cx, object, *f.parent, loc);
    if (object == Bad)
      return Bad;
    if (f.is_trivial && f.special != SpecialMember::None && f.function_kind != FunctionKind::Destructor &&
        u.decls.isNoexcept(f)) {
      // An assignment copies the bytes.
      const QualType from = f.type->params[0]->isReference()
                                ? f.type->params[0]
                                : u.types.referenceTo(f.parent->type.with(QualType::Const), false);
      const NodeId value = u.init.bindReference(cx, from, args[0], loc);
      if (value == Bad)
        return Bad;
      noteDropped(cx, f, loc);
      const NodeId bytes = u.nodes.add(cx, NodeKind::Load, f.parent->type, loc, u.init.referTo(cx, value, loc));
      const NodeId r = u.nodes.add(cx, NodeKind::Assign, cx.typeOf(object), loc, object, bytes);
      if (r != Bad)
        cx.node(r).flags |= Node::LValue;
      return r;
    }
    const NodeId self =
        u.nodes.cast(cx, u.init.addressOfObject(cx, object, loc), u.types.pointerTo(Classes::objectOf(f)));
    if (self == Bad)
      return Bad;
    converted.push_back(self);
    if (f.is_virtual && !is_qualified && !is_known) {
      callee = u.nodes.add(cx, NodeKind::VirtualCallee, u.types.pointerTo(f.type), loc);
      cx.node(callee).decl = &f;
    }
  }
  if (!u.init.convertArguments(cx, f, args, converted, loc))
    return Bad;
  if (callee == NodeId::None)
    callee = u.nodes.add(cx, NodeKind::Decay, u.types.pointerTo(f.type), loc, u.nodes.reference(cx, &f, loc));
  if (f.has_deduced_result)
    cx.node(callee).type = u.types.pointerTo(f.type);
  NodeId r = finishCall(cx, callee, f.type, converted, loc);
  if (r == Bad || !isImmediateCall(cx, f))
    return r;
  const bool outer = std::exchange(u.constants.interpreter.has_foreign_this, true);
  r = u.constants.evaluateImmediate(cx, r, loc);
  u.constants.interpreter.has_foreign_this = outer;
  return r;
}

NodeId Operators::callMember(const Cx &cx, Function &f, NodeId object, std::span<const NodeId> args, SourceLoc loc,
                             bool is_qualified, const Record *naming) {
  if (!f.is_static_member)
    return buildCall(cx, f, object, args, loc, is_qualified, naming);
  if (!f.hasExplicitObject() || object == NodeId::None) {
    const NodeId r = buildCall(cx, f, NodeId::None, args, loc, false, naming);
    if (object == NodeId::None || r == Bad || cx.is_unevaluated || cx.node(object).is(NodeKind::DeclRef))
      return r;
    // What the object does is done, too.
    const Node v = cx.node(r);
    const NodeId both = u.nodes.add(cx, NodeKind::Comma, v.type, loc, u.nodes.toVoid(cx, object), r);
    if (both != Bad)
      cx.node(both).flags = v.flags & (Node::LValue | Node::XValue);
    return both;
  }
  SmallVector<NodeId> all = {Overloading::writtenObject(cx, object)};
  all.insert(all.end(), args.begin(), args.end());
  return buildCall(cx, f, NodeId::None, all, loc);
}

NodeId Operators::callNamed(const Cx &cx, QualType type, NodeId object, std::string_view name,
                            std::span<const NodeId> args, SourceLoc loc) {
  if (object == Bad || std::ranges::find(args, Bad) != args.end())
    return Bad;
  Class &c = classOf(*type->record);
  SmallVector<Decl *> found;
  if (!u.lookup.findMembers(cx, c, u.lookup.special(name), found, loc))
    return Bad;
  if (found.empty())
    return cx.fail(loc, "no member named '" + std::string(name) + "' in '" + u.print(type.unqualified()) + "'");
  Overloads o;
  o.decls = u.arena.copy(std::span<Decl *const>(found)), o.naming = &c;
  SmallVector<NodeId> values(args.begin(), args.end());
  return callCXX(cx, nameDecl(cx, o, object, /*is_qualified=*/object == NodeId::None, loc), values, loc);
}

NodeId Operators::callValue(const Cx &cx, NodeId callee, SmallVector<NodeId> &args, SourceLoc loc) {
  if (callee == Bad || anyBad(args))
    return Bad;
  const QualType type = cx.typeOf(callee);
  if (type->isRecord()) {
    SmallVector<Decl *> found;
    const std::string name = "operator()";
    Class *owner = nullptr;
    if (!u.nodes.requireComplete(cx, type, loc) ||
        (!u.lookup.findMembers(cx, classOf(*type->record), u.lookup.special(name), found, loc, &owner) &&
         cx.failed()) ||
        !u.overloading.checkSubobject(cx, *type->record, owner, found, name, loc))
      return Bad;
    SmallVector<Candidate> candidates;
    SmallVector<Decl *> visible;
    u.overloading.collectOverloads(found, visible, /*keeps_using=*/true);
    u.overloading.addCandidates(cx, visible, callee, args, {}, false, candidates);
    const bool has_surrogate = u.overloading.addSurrogates(cx, callee, args, candidates);
    if (cx.failed())
      return Bad;
    if (found.empty() && !has_surrogate)
      return cx.fail(loc, "type '" + u.print(type.unqualified()) + "' does not provide a call operator");
    bool is_ambiguous;
    const Candidate *best = u.overloading.bestCandidate(candidates, is_ambiguous);
    if (!best) {
      const std::string object = "object of type '" + u.print(type) + "'";
      const Notes notes = candidates.empty()
                              ? u.overloading.explain(cx, visible, callee, args, {}, /*with_explicit=*/false,
                                                      /*is_address=*/false, /*is_ambiguous=*/false)
                              : u.overloading.explainTie(cx, candidates);
      cx.follow(
          loc,
          (candidates.empty() ? "no matching function for call to " + object : "call to " + object + " is ambiguous") +
              " (arguments: " + u.overloading.describeArguments(cx, args) + ")",
          {type});
      return u.addNotes(notes), Bad;
    }
    return best->function ? callMember(cx, *best->function, callee, args, loc)
                          : callValue(cx, buildCall(cx, *best->conversions[0].function, callee, {}, loc), args, loc);
  }
  const Node n = cx.node(callee);
  // (object.*pointer)(args)
  const bool is_member = n.is(NodeKind::MemberAccess) && n.type->isFunction();
  SmallVector<NodeId> converted;
  QualType f;
  if (is_member) {
    f = n.type;
    converted.push_back(n.a);
    callee = u.nodes.add(cx, NodeKind::MemberCallee, u.types.pointerTo(f), loc, n.b);
  } else {
    callee = u.nodes.rvalue(cx, callee);
    if (callee == Bad)
      return Bad;
    if (!cx.typeOf(callee)->isPointer() || !cx.typeOf(callee).element()->isFunction())
      return cx.fail(loc,
                     "called object type '" + u.print(cx.typeOf(callee)) + "' is not a function or function pointer");
    f = cx.typeOf(callee).element();
  }
  const size_t num_params = f->params.size();
  if (args.size() < num_params || (args.size() > num_params && !f->is_variadic))
    return cx.fail(loc, "wrong number of arguments: expected " + std::to_string(num_params) + ", have " +
                            std::to_string(args.size()));
  for (size_t i = 0; i != args.size(); ++i)
    converted.push_back(i < num_params ? u.init.passedArgument(cx, f->params[i], args[i])
                                       : u.init.variadicArgument(cx, args[i]));
  return finishCall(cx, callee, f, converted, loc);
}

NodeId Operators::callCXX(const Cx &cx, NodeId callee, SmallVector<NodeId> &args, SourceLoc loc) {
  if (callee == Bad || anyBad(args))
    return Bad;
  if (u.nodes.isOpen(cx, callee))
    return callee;
  const Node n = cx.node(callee);
  if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Function && as<Function>(n.decl)->builtin)
    return u.nodes.call(cx, callee, args, loc);
  if (!n.is(NodeKind::OverloadSet))
    return callValue(cx, callee, args, loc);
  const Overloads o = u.overloads[uint32_t(n.b)];
  SmallVector<Decl *> found;
  u.overloading.collectOverloads(o.decls, found, /*keeps_using=*/true);
  const bool is_member = !found.empty() && found[0]->scope && found[0]->scope->kind == DeclScope::Class;
  if (!(n.extra & (Qualified | Parenthesized | AddressTaken)) && !is_member && o.name) {
    SmallVector<Decl *> by_args;
    u.lookup.byArguments(cx, *o.name, args, by_args);
    if (cx.failed())
      return Bad;
    u.overloading.addOverloads(by_args, found);
  }
  if (found.empty())
    return failUndeclared(cx, o, loc);
  // Without arguments between <> it is still a template that is meant.
  static constexpr TemplateArg none;
  std::span<const TemplateArg> explicit_args;
  if (o.has_args)
    explicit_args = o.args.empty() ? std::span(&none, 0) : o.args;
  const std::string_view name = found[0]->name ? found[0]->name->name : "";
  Function *f = u.overloading.resolve(cx, found, n.a, args, explicit_args, /*with_explicit=*/true, name, loc, {},
                                      is_member && n.extra & AddressTaken);
  if (!f)
    return Bad;
  if (u.builtins.isKnown(cx, *f)) {
    const uint32_t num_nodes = cx.body().nodes.size();
    SmallVector<NodeId> copy = args;
    if (const NodeId r = u.builtins.builtinCall(cx, f->builtin, copy, loc); r != NodeId::None)
      return r;
    // Initializers that were read meanwhile are in the body of the unit.
    if (&cx.body() != &u.unit.globals)
      cx.body().nodes.shrink(num_nodes);
  }
  const Record *naming = is_member ? o.naming : nullptr;
  if ((n.extra & ImplicitObject) && isInLambda(cx) && (!f->is_static_member || f->hasExplicitObject())) {
    NodeId object = n.a;
    while (!cx.node(object).is(NodeKind::Opaque) && !cx.node(object).is(NodeKind::Load))
      object = cx.node(object).a;
    if (cx.node(object).is(NodeKind::Opaque)) {
      const NodeId self = u.classes.thisPointer(cx, loc);
      if (self == Bad)
        return Bad;
      cx.node(object) = Node(cx.node(self));
    }
  }
  const bool has_no_object = (n.extra & ImplicitObject) && f->is_static_member && !f->hasExplicitObject();
  return callMember(cx, *f, has_no_object ? NodeId::None : n.a, args, loc, n.extra & Qualified, naming);
}

void Operators::noteDropped(const Cx &cx, const Function &f, SourceLoc loc) {
  if (cx.is_unevaluated && !u.decls.isNoexcept(f))
    cx.node(u.nodes.add(cx, NodeKind::Destroy, u.types.voidType(), loc)).decl = &f;
}

// `whole`: the class of the object before its conversion to the base that is destroyed.
NodeId Operators::destroyNode(const Cx &cx, NodeId object, const Record &whole, bool is_qualified, SourceLoc loc) {
  if (object == Bad)
    return Bad;
  const Record &r = *cx.typeOf(object)->record;
  if (!r.destructor)
    return u.nodes.toVoid(cx, object);
  if (r.destructor->is_deleted)
    return cx.fail(loc, "attempt to use a deleted function");
  if (!checkAccess(cx, *r.destructor, loc, nullptr, &whole))
    return Bad;
  if (r.destructor->is_trivial) {
    noteDropped(cx, *r.destructor, loc);
    return u.nodes.toVoid(cx, object);
  }
  NodeId n = u.nodes.add(cx, NodeKind::Destroy, u.types.voidType(), loc, object);
  cx.node(n).decl = r.destructor;
  cx.node(n).extra = r.destructor->is_virtual && !is_qualified && !r.is_final;
  return n;
}

//===----------------------------------------------------------------------===//
// new and delete
//===----------------------------------------------------------------------===//

static bool isAlignmentType(QualType t) {
  return t->isEnum() && t->enumeration->is_scoped && t->enumeration->name &&
         t->enumeration->name->name == "align_val_t";
}

bool Operators::findAllocation(const Cx &cx, QualType type, const Identifier *name, SmallVector<Decl *> &found,
                               SourceLoc loc) {
  SmallVector<Decl *> all;
  if (type && type->isRecord() && u.decls.complete(classOf(*type->record)))
    u.lookup.findMembers(cx, classOf(*type->record), name, all, loc);
  // The members are ambiguous. A declaration in a header that is read after an error counts as invalid.
  if (cx.failed())
    return false;
  const bool is_member = !all.empty();
  if (!is_member)
    u.lookup.add(cx, u.global.find(name), nullptr, all);
  u.overloading.collectOverloads(all, found);
  erase_if(found,
           [&](Decl *d) { return d->kind == DeclKind::Function && as<Fn>(d)->tree && !u.decls.typed(as<Fn>(*d)); });
  return is_member;
}

// Whether `d` is a destroying operator delete, which is a member.
static bool isDestroying(const Decl *d) {
  if (d->kind != DeclKind::Function || !as<Function>(d)->parent || d->type->params.size() < 2)
    return false;
  const QualType tag = d->type->params[1];
  return tag->isRecord() && tag->record->name && tag->record->name->name == "destroying_delete_t";
}

bool Operators::findFreeing(const Cx &cx, QualType type, const Identifier *name, SmallVector<Decl *> &found,
                            SourceLoc loc) {
  const bool is_member = findAllocation(cx, type, name, found, loc);
  erase_if(found, isDestroying);
  return is_member && found.empty() ? findAllocation(cx, QualType(), name, found, loc) : is_member;
}

// The elements of an array follow each other without space, whatever a typedef says about their alignment.
static bool checkElement(Unit &u, const Cx &cx, QualType element, SourceLoc loc) {
  if (element->is_dependent || !isComplete(element) || element->isFunction() || element->isVoid() || !sizeOf(element) ||
      !(sizeOf(element) % alignOf(element)))
    return true;
  auto bytes = [](uint64_t n) { return std::to_string(n) + (n == 1 ? " byte" : " bytes"); };
  return cx.failTo(loc, "size of array element of type '" + u.print(element) + "' (" + bytes(sizeOf(element)) +
                            ") isn't a multiple of its alignment (" + bytes(alignOf(element)) + ")");
}

// The usual deallocation function that [expr.delete]/9 selects, or null. Sets `flags` to the parameters it has.
static Function *selectDelete(Unit &u, std::span<Decl *const> found, bool is_aligned, bool wants_size,
                              unsigned &flags) {
  Function *best = nullptr;
  int best_score = -1;
  for (Decl *d : found) {
    if (d->kind != DeclKind::Function)
      continue;
    auto &f = as<Function>(*d);
    const std::span<const QualType> p = f.type->params;
    if (p.empty() || !p[0]->isPointer())
      continue;
    unsigned own = 0;
    size_t i = 1;
    if (isDestroying(d))
      own |= DeleteDestroying, ++i;
    if (i != p.size() && p[i]->canonical == u.types.sizeType()->canonical)
      own |= DeleteSized, ++i;
    if (i != p.size() && isAlignmentType(p[i]))
      own |= DeleteAligned, ++i;
    if (i != p.size())
      continue;
    const int score = (bool(own & DeleteDestroying) << 2) + ((bool(own & DeleteAligned) == is_aligned) << 1) +
                      (bool(own & DeleteSized) == wants_size);
    if (score > best_score)
      best = &f, best_score = score, flags = own;
  }
  return best;
}

Function *Operators::findDelete(const Cx &cx, QualType type, bool is_array, bool is_global, unsigned &flags,
                                SourceLoc loc, bool may_destroy, bool is_frame) {
  const Identifier *name = u.lookup.special(is_array ? "operator delete[]" : "operator delete");
  while (type->isArray())
    type = type.element();
  // The aligned ones are only declared when something needs them.
  const bool is_aligned =
      u.options.lang.hasAlignedNew() && !type->isVoid() && !is_frame && u.nodes.tryComplete(type) && alignOf(type) > 16;
  if (is_aligned)
    u.builtins.alignmentType();
  SmallVector<Decl *> found;
  const QualType owner = is_global ? QualType() : type;
  const bool is_member =
      may_destroy ? findAllocation(cx, owner, name, found, loc) : findFreeing(cx, owner, name, found, loc);
  const bool wants_size = is_member ? is_frame
                                    : u.options.sized_deallocation && u.nodes.tryComplete(type) && !type->isVoid() &&
                                          (!is_array || cookieSize(cx, type));
  Function *best = selectDelete(u, found, is_aligned, wants_size, flags);
  // If a constructor throws, the memory is not freed then.
  if (!best && !may_destroy)
    return nullptr;
  if (!best) {
    cx.follow(loc, "no suitable 'operator delete' for '" + u.print(type) + "'", {name, type});
    return nullptr;
  }
  return noteUse(cx, *best, loc, type->isRecord() ? type->record : nullptr) ? best : nullptr;
}

uint32_t Operators::cookieSize(const Cx &cx, QualType type) {
  while (type->isArray())
    type = type.element();
  if (!type->isRecord() || !u.nodes.tryComplete(type))
    return 0;
  const Record &r = *type->record;
  bool needs_size = !r.has_trivial_destructor;
  if (!needs_size) {
    // If the functions of several bases are ambiguous, only ::delete[] can free the array, and it needs no cookie.
    Attempt attempt(cx);
    SmallVector<Decl *> found;
    unsigned flags = 0;
    needs_size = findAllocation(attempt.cx, type, u.lookup.special("operator delete[]"), found, 0) &&
                 !attempt.cx.failed() &&
                 selectDelete(u, found, u.options.lang.hasAlignedNew() && alignOf(type) > 16, false, flags) &&
                 (flags & DeleteSized);
  }
  // The ABI of Arm has the size of an element in it, too.
  return needs_size ? std::max(u.options.target.isMacOS() ? 16u : 8u, alignOf(type)) : 0;
}

// The value of one object made by new, or None if nothing happens. Replaces auto and the like in the type.
static NodeId initializeAllocated(Unit &u, const Cx &outer, const Allocated &a, QualType &type, SourceLoc loc) {
  Cx cx = outer;
  // The object is none, though it may be made for one.
  cx.initialized_variable = nullptr;
  const bool is_deduced = u.init.containsAuto(type) || type->kind == TypeKind::TemplateId;
  if (u.init.containsAuto(type) && !a.has_init)
    return cx.fail(loc, "new expression for type '" + u.print(type) + "' requires a constructor argument");
  if (a.has_init && !a.is_list && a.init.empty() && !is_deduced)
    return u.init.initializeValue(cx, type, loc);
  if (is_deduced && !u.init.deduceInitialized(cx, type, a.init, a.is_list, InitKind::Direct, loc))
    return Bad;
  if (a.is_list)
    return u.init.initialize(cx, type, a.init[0], InitKind::Direct, loc);
  if (a.has_init)
    return u.init.initializeDirect(cx, type, a.init, loc);
  const NodeId value = u.init.initializeDefault(cx, type, loc);
  if (value != Bad && Classes::isTopConst(type) && !u.init.hasDefaultValue(cx, type))
    return cx.fail(loc, "default initialization of an object of const type '" + u.print(type) + "'" +
                            (type->isRecord() ? " without a user-provided default constructor" : ""));
  return value;
}

// The same for the elements of an array: the first ones in info.init, others in info.filler. `count`: None if the
// initializer says how many there are.
static bool initializeElements(Unit &u, const Cx &cx, const Allocated &a, QualType type, NodeId &count, NewInfo &info,
                               SourceLoc loc) {
  const bool is_deduced_count = count == NodeId::None;
  if (!u.nodes.requireComplete(cx, type, loc, "allocation of incomplete type"))
    return false;
  if (!a.has_init) {
    if (is_deduced_count)
      return cx.failTo(loc, "array size must be specified in new expression with no initializer");
    info.filler = u.init.initializeDefault(cx, type, loc);
    if (info.filler != Bad && Classes::isTopConst(type) && !u.init.hasDefaultValue(cx, type))
      return cx.failTo(loc, "default initialization of an object of const type '" + u.print(type) + "'");
  } else if (!a.is_list && a.init.empty()) {
    info.filler = u.init.initializeValue(cx, type, loc);
  } else {
    QualType array = u.types.unboundedArrayOf(type);
    if (!a.is_list && !u.since(LangOptions::CXX20) && !(a.init.size() == 1 && cx.typeOf(a.init[0])->isArray()))
      return cx.failTo(loc, "array 'new' cannot have initialization arguments");
    const NodeId list = a.is_list ? a.init[0] : u.init.bracedList(cx, a.init, loc);
    if (list == Bad)
      return false;
    if (!a.is_list || !u.init.listOf(cx, list).empty()) {
      info.init = u.init.initializeArray(cx, array, list, loc, /*is_braced=*/a.is_list);
      if (info.init == Bad)
        return false;
      info.num_inits = array->count;
    }
    if (is_deduced_count)
      count = u.nodes.constant(cx, info.num_inits, u.types.sizeType(), loc);
    const bool is_known = u.nodes.isIntConst(cx, count);
    if (!is_known || cx.node(count).int_value > info.num_inits)
      info.filler = u.init.initializeRest(cx, type, a.is_list, loc);
  }
  // [expr.new]/7: new T[]() has no initial elements.
  if (count == NodeId::None)
    count = u.nodes.constant(cx, 0, u.types.sizeType(), loc);
  return info.filler != Bad;
}

NodeId Operators::allocate(const Cx &outer, const Allocated &a, SourceLoc loc) {
  Cx cx = outer;
  cx.initialized_variable = nullptr;
  if (!a.type || a.count == Bad || anyBad(a.placement) || anyBad(a.init))
    return Bad;
  const std::span<const NodeId> placement = a.placement;
  QualType type = a.type;
  NodeId count = a.count;
  bool is_array = a.is_array;
  if (!is_array && type->isArray()) {
    is_array = true;
    if (!type->is_unbounded)
      count = u.nodes.countOf(cx, type, loc);
    type = type.element();
  }
  if (isVariable(type))
    return cx.fail(loc, "array size is not a constant expression");
  if (is_array && u.init.containsAuto(type))
    return cx.fail(loc, "cannot allocate array of 'auto'");
  if (is_array && !checkElement(u, cx, type, loc))
    return Bad;
  if (type->isReference())
    return cx.fail(loc, "cannot allocate reference type '" + u.print(type) + "' with new");

  // The value.
  NewInfo info{};
  info.init = info.filler = info.count = NodeId::None;
  if (is_array) {
    if (!initializeElements(u, cx, a, type, count, info, loc))
      return Bad;
  } else {
    info.init = initializeAllocated(u, cx, a, type, loc);
    if (info.init == Bad)
      return Bad;
  }
  if (type->isReference() || type->isFunction() ||
      !u.nodes.requireComplete(cx, type, loc, "allocation of incomplete type") ||
      !u.classes.checkConcrete(cx, type, loc))
    return cx.failed() ? Bad : cx.fail(loc, "cannot allocate an object of type '" + u.print(type) + "'");
  info.type = type;
  if (is_array) {
    // C++14: it is converted.
    count = u.since(LangOptions::CXX14) && count != Bad && cx.typeOf(count)->isRecord()
                ? u.init.convertCopy(cx, u.types.sizeType(), count, "converting to", cx.locOf(count))
                : contextualInteger(cx, count);
    if (count != Bad && cx.typeOf(count)->isFloat() && u.since(LangOptions::CXX14))
      count = u.nodes.cast(cx, count, u.types.sizeType());
    if (count == Bad)
      return Bad;
    if (!cx.typeOf(count)->isInteger() || (cx.typeOf(count)->isEnum() && cx.typeOf(count)->enumeration->is_scoped))
      return cx.fail(loc, "array size expression has non-integer type '" + u.print(cx.typeOf(count)) + "'");
    // [expr.new]/8: an invalid length that is a constant expression is an error. The value must not replace the
    // expression, in which std::is_constant_evaluated() is false. An unevaluated one instantiates nothing (CWG2392).
    if (__int128 value; (!cx.is_unevaluated || u.nodes.isIntConst(cx, count)) &&
                        u.constants.constantInteger(cx, count, value) && !u.constants.hasAskedIfConstant()) {
      if (isSigned(cx.typeOf(count)) && value < 0)
        return cx.fail(loc, "array size is negative");
      if (value > INT64_MAX / std::max<__int128>(1, sizeOf(type)))
        return cx.fail(loc, "the array is too large");
      if (value < info.num_inits)
        return cx.fail(loc, "excess elements in array initializer");
    }
    info.count = u.nodes.cast(cx, u.nodes.promote(cx, count), u.types.sizeType());
    if (info.count == Bad)
      return Bad;
    // A negative number becomes a huge one, which fails.
    info.cookie = cookieSize(cx, type);
  }

  // The function that allocates.
  const Identifier *name = u.lookup.special(is_array ? "operator new[]" : "operator new");
  QualType object = type;
  while (object->isArray())
    object = object.element();
  const bool is_aligned = alignOf(type) > 16 && u.options.lang.hasAlignedNew();
  const QualType alignment = is_aligned ? u.builtins.alignmentType() : QualType();
  const QualType owner = a.is_global ? QualType() : object;
  SmallVector<Decl *> found;
  const bool is_member = findAllocation(cx, owner, name, found, loc);
  SmallVector<NodeId> args{u.nodes.opaque(cx, u.types.sizeType(), loc)};
  SmallVector<Candidate> candidates;
  if (alignment) {
    SmallVector<NodeId> with_align = args;
    with_align.push_back(u.nodes.opaque(cx, alignment, loc));
    with_align.insert(with_align.end(), placement.begin(), placement.end());
    u.overloading.addCandidates(cx, found, NodeId::None, with_align, {}, false, candidates);
    info.has_align = !candidates.empty();
    if (info.has_align)
      args = with_align;
  }
  if (!info.has_align)
    args.insert(args.end(), placement.begin(), placement.end());
  if (cx.failed())
    return Bad;
  Function *allocate = u.overloading.resolve(cx, found, NodeId::None, args, {}, false, name->name, loc);
  const Record *const naming = owner && owner->isRecord() ? owner->record : nullptr;
  if (!allocate || !noteUse(cx, *allocate, loc, naming))
    return Bad;
  SmallVector<NodeId> converted;
  if (!u.init.convertArguments(cx, *allocate, args, converted, loc))
    return Bad;
  info.allocate = allocate;
  const size_t num_fixed = 1 + info.has_align;
  info.placement = u.arena.copy(std::span<const NodeId>(converted).subspan(num_fixed));
  info.may_return_null = u.decls.isNoexcept(*allocate);
  // Placement new of the library returns its argument, and nothing has to be remembered.
  if (!is_member && placement.size() == 1 && allocate->type->params.size() == 2 &&
      allocate->type->params[1]->canonical == u.types.pointerTo(u.types.voidType())->canonical) {
    info.cookie = 0;
    info.may_return_null = false;
  }

  // Default arguments count as if they were written.
  const bool is_placement = allocate->type->params.size() != num_fixed || allocate->type->is_variadic;
  // The one that frees if the constructor throws.
  const bool may_throw = info.init != NodeId::None || info.filler != NodeId::None;
  if ((may_throw || is_member) && !is_placement) {
    // A class says whether it can be freed, although nothing may throw.
    unsigned flags = 0;
    Function *const f = findDelete(cx, type, is_array, a.is_global, flags, loc, /*may_destroy=*/false);
    if (!f && cx.failed())
      return Bad;
    if (may_throw)
      info.free = f;
    info.frees_with_size = flags & DeleteSized;
    info.frees_with_align = flags & DeleteAligned;
  } else if (may_throw || is_member) {
    const Identifier *delete_name = u.lookup.special(is_array ? "operator delete[]" : "operator delete");
    SmallVector<Decl *> deletes;
    // Those of the class hide the global ones, whichever operator new it is.
    findFreeing(cx, owner, delete_name, deletes, loc);
    SmallVector<QualType> params(allocate->type->params.begin(), allocate->type->params.end());
    params[0] = u.types.pointerTo(u.types.voidType());
    const QualType wanted =
        u.types.function(u.types.voidType(), params, /*has_prototype=*/true, allocate->type->is_variadic);
    // Several that match free nothing.
    unsigned num_matches = 0;
    for (Decl *d : deletes) {
      Function *f = d->kind == DeclKind::Template ? u.deduction.fromType(cx, u.templates.templateOf(*d), {}, wanted)
                                                  : as<Function>(d);
      if (f && f != info.free && u.types.withoutNoexcept(f->type)->canonical == wanted->canonical)
        info.free = f, ++num_matches;
    }
    if (num_matches > 1)
      info.free = nullptr;
  }
  // delete(p, size) frees what new without arguments allocates, unless the class also has delete(p).
  if (const Function *f = info.free; f && is_placement && f->type->params.size() == 2 && !f->type->is_variadic &&
                                     u.overloading.isSame(f->type->params[1], u.types.sizeType())) {
    bool has_plain = !f->parent && !u.options.sized_deallocation;
    SmallVector<Decl *> others;
    if (f->parent)
      u.lookup.ownMembers(classOf(*f->parent), f->name, others);
    for (const Decl *d : others)
      has_plain |= d->kind == DeclKind::Function && d->type && d->type->params.size() == 1;
    if (!has_plain)
      return cx.fail(loc, "'new' expression with placement arguments refers to non-placement 'operator delete'");
  }
  if (info.free && is_placement && !noteUse(cx, const_cast<Function &>(*info.free), loc, naming))
    return Bad;
  if (!may_throw)
    info.free = nullptr;
  if (is_array && object->isRecord() && !u.classes.useDestructor(cx, *object->record, loc))
    return Bad;
  if (u.references)
    for (const NodeId init : {info.init, info.filler})
      if (init != NodeId::None && cx.node(init).is(NodeKind::Construct))
        u.references->constructs(cx, *cx.node(init).decl);
  const uint32_t number = cx.body().news.push(info);
  return u.nodes.add(cx, NodeKind::New, u.types.pointerTo(type), loc, NodeId(number));
}

NodeId Operators::deleteObject(const Cx &cx, NodeId e, bool is_array, bool is_global, SourceLoc loc) {
  e = resolveName(cx, e);
  if (e == Bad)
    return Bad;
  if (cx.typeOf(e)->isRecord()) {
    // The only conversion to a pointer.
    std::vector<QualType> to;
    u.overloading.operandTypes(cx, e, false, to);
    std::erase_if(to, [](QualType x) { return !x->isPointer(); });
    if (to.size() == 1)
      e = u.init.convertCopy(cx, to[0], e, "converting to", loc);
  }
  e = u.nodes.rvalue(cx, e);
  if (e == Bad)
    return Bad;
  if (!cx.typeOf(e)->isPointer() || cx.typeOf(e).element()->isFunction())
    return cx.fail(loc, "cannot delete expression of type '" + u.print(cx.typeOf(e)) + "'");
  if (cx.typeOf(e).element()->isVoid() && cx.rejectsExtensions())
    return cx.fail(loc, "cannot delete expression with pointer-to-'void' type '" + u.print(cx.typeOf(e)) + "'");
  const QualType type = cx.typeOf(e).element();
  // As clang does, "delete p" with a pointer to an array is "delete[] p".
  is_array |= type->isArray();
  QualType object = type;
  while (object->isArray())
    object = object.element();
  if (object->isRecord())
    u.decls.complete(classOf(*object->record));
  unsigned flags = 0;
  Function *f = findDelete(cx, type, is_array, is_global, flags, loc);
  if (!f)
    return Bad;
  // The object is passed as a pointer to the class that declares a destroying operator delete.
  if (object->isRecord() && (flags & DeleteDestroying)) {
    const QualType param = f->type->params[0];
    if (!checkBaseAccess(cx, *object->record, *param.element()->record, loc) ||
        u.overloading.pointerToBase(cx, u.nodes.opaque(cx, u.types.pointerTo(object), loc), param, loc) == Bad)
      return Bad;
  }
  // A destroying operator delete calls the destructor itself.
  if (const Function *d = object->isRecord() ? object->record->destructor : nullptr;
      d && (!(flags & DeleteDestroying) || d->is_virtual)) {
    if (!checkAccess(cx, *d, loc, nullptr, object->record))
      return Bad;
    if (d->is_deleted)
      return cx.fail(loc, "attempt to use a deleted function");
  }
  NodeId r = u.nodes.add(cx, NodeKind::Delete, u.types.voidType(), loc, e);
  cx.node(r).b = NodeId(is_array ? cookieSize(cx, type) : 0);
  cx.node(r).decl = f;
  cx.node(r).extra = flags | (is_array ? DeleteArray : 0) | (is_global ? unsigned(DeleteGlobal) : 0);
  return r;
}

NodeId Operators::contextualInteger(const Cx &cx, NodeId e, bool is_switch) {
  if (e == Bad || !cx.typeOf(e)->isRecord())
    return u.nodes.rvalue(cx, e);
  std::vector<QualType> to;
  u.overloading.operandTypes(cx, e, false, to);
  std::erase_if(to, [](QualType x) { return !x->isInteger(); });
  if (to.size() == 1)
    return u.init.convertCopy(cx, to[0], e, "converting to", cx.locOf(e));
  if (is_switch && to.empty())
    return cx.fail(cx.locOf(e),
                   "statement requires expression of integer type ('" + u.print(cx.typeOf(e)) + "' invalid)");
  if (is_switch)
    return cx.fail(cx.locOf(e), "multiple conversions from switch condition type '" + u.print(cx.typeOf(e)) +
                                    "' to an integral or enumeration type");
  return cx.fail(cx.locOf(e), "value of type '" + u.print(cx.typeOf(e)) + "' does not convert to one integer type");
}

//===----------------------------------------------------------------------===//
// Exceptions and types at run time
//===----------------------------------------------------------------------===//

NodeId Operators::throwValue(const Cx &cx, NodeId e, SourceLoc loc) {
  if (e == NodeId::None)
    return u.nodes.add(cx, NodeKind::Throw, u.types.voidType(), loc);
  e = resolveName(cx, e);
  if (e == Bad)
    return Bad;
  if (cx.typeOf(e)->isArray() || cx.typeOf(e)->isFunction())
    e = u.nodes.rvalue(cx, e);
  if (e == Bad)
    return Bad;
  const QualType type = cx.typeOf(e).unqualified();
  QualType object = type;
  const bool is_pointer = type->isPointer() && !type.element()->isVoid() && !type.element()->isFunction();
  if (is_pointer)
    object = type.element();
  if (type->isVoid() ||
      !u.nodes.requireComplete(cx, object, loc,
                               is_pointer ? "cannot throw pointer to object of incomplete type"
                                          : "cannot throw object of incomplete type") ||
      !u.classes.checkConcrete(cx, type, loc))
    return cx.failed() ? Bad : cx.fail(loc, "cannot throw object of incomplete type '" + u.print(type) + "'");
  // A variable that does not outlive the exception is moved.
  if (const Variable *v = movableVariable(cx, e);
      v &&
      (v->is_parameter ? !cx.state->try_scope && !cx.state->is_function_tried : v->local_scope >= cx.state->try_scope))
    e = moveIfPossible(cx, type, e, loc);
  e = u.init.convertCopy(cx, type, e, "throwing", loc);
  if (e == Bad || (type->isRecord() && !u.classes.useDestructor(cx, *type->record, loc, "exception object of type")))
    return Bad;
  return u.nodes.add(cx, NodeKind::Throw, u.types.voidType(), loc, e);
}

const Variable *Operators::movableVariable(const Cx &cx, NodeId e) {
  if (e == Bad)
    return nullptr;
  const Node n = cx.node(e);
  if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Variable) {
    const auto *v = as<Variable>(n.decl);
    if ((v->is_local || v->is_parameter) && v->function == cx.function() && !v->type.isVolatile())
      return v;
  }
  if (n.is(NodeKind::Deref) && cx.node(n.a).is(NodeKind::Load) && cx.typeOf(n.a)->kind == TypeKind::RValueReference &&
      cx.node(cx.node(n.a).a).is(NodeKind::DeclRef)) {
    const auto *v = as<Variable>(cx.node(cx.node(n.a).a).decl);
    if ((v->is_local || v->is_parameter) && v->function == cx.function() && !n.type.isVolatile())
      return v;
  }
  return nullptr;
}

NodeId Operators::moveIfPossible(const Cx &cx, QualType type, NodeId e, SourceLoc loc) {
  // Only the overload resolution for a constructor takes an rvalue first.
  if (e == Bad || !type->isRecord())
    return e;
  // Of its own class the constructor decides: A(A &) copies it only as an lvalue.
  if (cx.typeOf(e)->isRecord() && type->record == cx.typeOf(e)->record &&
      !u.classes.selectSpecial(cx, *type->record, SpecialMember::MoveConstructor, cx.typeOf(e).isConst()))
    return e;
  const NodeId moved = u.init.toXValue(cx, e, loc);
  const Conversion c = moved == Bad ? Conversion() : u.overloading.conversionTo(cx, moved, type);
  // An ambiguous overload resolution fails, too, and the second one takes an lvalue.
  return c && !c.is_ambiguous ? moved : e;
}

QualType Operators::typeInfoType(const Cx &cx, SourceLoc loc) {
  const Decl *d = targetOf(u.lookup.inStd("type_info"));
  if (!d || d->kind != DeclKind::Record) {
    cx.fail(loc, "you need to include <typeinfo> before using the 'typeid' operator");
    return {};
  }
  return d->type.with(QualType::Const);
}

NodeId Operators::typeidOf(const Cx &cx, const TypeTree *tree, const ExprTree *operand, bool has_lambda,
                           SourceLoc loc) {
  if (!u.options.rtti)
    return cx.fail(loc, "use of typeid requires -frtti");
  const QualType info = typeInfoType(cx, loc);
  if (!info)
    return Bad;
  QualType type;
  NodeId object = NodeId::None;
  if (tree) {
    type = u.type_trees.of(cx, *tree);
  } else {
    // Only a glvalue of a polymorphic class is evaluated. What has a lambda is checked once, as if it was evaluated:
    // each check makes a closure type, which counts for the mangled names of others.
    bool is_evaluated = has_lambda;
    auto check = [&](const Cx &c) {
      const NodeId e = resolveName(c, u.exprs.check(c, *operand));
      if (e == Bad)
        return false;
      type = c.typeOf(e);
      is_evaluated = c.node(e).isLValue() && type->isRecord() && u.decls.complete(classOf(*type->record)) &&
                     type->record->is_polymorphic;
      // The type of an object that is named is known.
      if (is_evaluated && !c.node(e).is(NodeKind::DeclRef))
        object = e;
      return true;
    };
    if (!has_lambda && !check(UnevaluatedOperand(*this, cx).cx))
      return Bad;
    if (is_evaluated) {
      object = NodeId::None;
      const unsigned outer_temporaries = cx.state->num_temporaries;
      const uint32_t first_node = cx.body().nodes.size();
      if (!check(cx))
        return Bad;
      if (!is_evaluated) {
        cx.state->num_temporaries = outer_temporaries;
        markUnevaluated(cx, first_node);
      }
    }
  }
  if (!type)
    return Bad;
  if (type->isReference())
    type = type.element();
  type = u.types.unqualified(type);
  if (type->isRecord() && !u.nodes.requireComplete(cx, type, loc))
    return Bad;
  if (isVariablyModified(type))
    return cx.fail(loc, "'typeid' of variably modified type '" + u.print(type) + "'");
  // [dcl.fct]/6: typeid is not among the places for a function type with a cv-qualifier-seq or a ref-qualifier.
  if (type->isFunction() && (type->method_quals || type->ref_qualifier))
    return cx.fail(loc, "type operand '" + u.print(type) + "' of 'typeid' cannot have qualifiers");
  const NodeId r = u.nodes.add(cx, NodeKind::TypeInfoOf, info, loc, object, u.nodes.opaque(cx, type, loc));
  cx.node(r).flags = Node::LValue;
  return r;
}

static Cx operandContext(Operators &operators, const Cx &outer, std::optional<Scratch> &scratch) {
  Cx c = outer.unevaluated();
  if (!outer.state->is_shared)
    return c;
  c.state = &scratch.emplace().state;
  if (outer.initialized_object != NodeId::None)
    c.initialized_object = operators.u.nodes.opaque(c, outer.typeOf(outer.initialized_object), 0);
  return c;
}

UnevaluatedOperand::UnevaluatedOperand(Operators &operators, const Cx &outer)
    : operators(operators), outer_temporaries(outer.state->num_temporaries),
      cx(operandContext(operators, outer, scratch)), first_node(cx.body().nodes.size()) {}

void Operators::markUnevaluated(const Cx &cx, uint32_t start) {
  for (uint32_t i = start; i < cx.body().nodes.size(); ++i)
    cx.node(NodeId(i)).flags |= Node::Unevaluated;
}

bool Operators::checkTemporaries(const Cx &cx, uint32_t start, NodeId top) {
  while (top != NodeId::None && cx.node(top).is(NodeKind::Comma))
    top = cx.node(top).b;
  for (uint32_t i = start; i < cx.body().nodes.size(); ++i)
    if (const Node n = cx.node(NodeId(i)); n.is(NodeKind::Call) && n.type->isRecord() && NodeId(i) != top)
      if (!u.classes.useDestructor(cx, *n.type->record, n.loc))
        return false;
  return true;
}

bool Operators::isDestroyedQuietly(const Cx &cx, NodeId e) {
  if (e == Bad || cx.node(e).isLValue() || !cx.typeOf(e)->isRecord())
    return true;
  const Function *destructor = cx.typeOf(e)->record->destructor;
  return !destructor || u.decls.isNoexcept(*destructor);
}

NodeId Operators::noexceptOf(const Cx &cx, const ExprTree &tree, SourceLoc loc) {
  bool throws;
  {
    const UnevaluatedOperand operand(*this, cx);
    const NodeId e = resolveName(operand.cx, u.exprs.check(operand.cx, tree));
    if (e == Bad)
      return Bad;
    throws = u.classes.canAnyThrow(operand.cx.body(), operand.first_node) || !isDestroyedQuietly(operand.cx, e);
    if (!checkTemporaries(operand.cx, operand.first_node))
      return Bad;
  }
  return u.nodes.constant(cx, !throws, u.types.get(TypeKind::Bool), loc);
}
} // namespace lamvil::front
