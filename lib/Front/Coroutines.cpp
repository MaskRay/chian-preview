//===- Coroutines.cpp - co_await, co_yield, co_return ---------------------===//
#include "Front/Unit.h"
#include "HIR/Operands.h"

namespace lamvil::front {
static bool hasObject(const Fn &f) { return f.parent && !f.is_static_member && !f.hasExplicitObject(); }

bool Coroutines::hasMember(const Cx &cx, QualType type, std::string_view name, SourceLoc loc) {
  Lookup::Found found;
  return u.lookup.findMembers(cx, as<Class>(*type->record), u.lookup.special(name), found, loc) && !found.empty();
}

NodeId Coroutines::callPromise(const Cx &cx, std::string_view name, std::span<const NodeId> args, SourceLoc loc) {
  const Variable &promise = *cx.body().coroutine->promise;
  return u.operators.callNamed(cx, promise.type, u.operators.nameVariable(cx, promise, loc), name, args, loc);
}

// The function that a call calls, also behind the reference that it returns, or null.
static const Decl *calledBy(const Cx &cx, NodeId e) {
  while (cx.node(e).is(NodeKind::Deref) || cx.node(e).is(NodeKind::CompoundLiteral))
    e = cx.node(e).a;
  if (!cx.node(e).is(NodeKind::Call))
    return nullptr;
  const Node &callee = cx.node(cx.node(e).a);
  return callee.is(NodeKind::Decay)           ? cx.node(callee.a).decl
         : callee.is(NodeKind::VirtualCallee) ? callee.decl
                                              : nullptr;
}

//===----------------------------------------------------------------------===//
// Await
//===----------------------------------------------------------------------===//

bool Coroutines::checkContext(const Cx &cx, Tok word, SourceLoc loc) {
  bool is_valid = true;
  auto fail = [&](const char *where) {
    if (is_valid || cx.errors->goOn())
      cx.fail(loc, std::string("'") + spelling(word) + "' cannot be used " + where);
    return is_valid = false;
  };
  if (word != Tok::CoReturn && cx.state->is_in_handler)
    return fail("in the handler of a try block");
  const Fn *const f = cx.function();
  if (!f || cx.default_loc || !cx.body().coroutine)
    return fail("outside a function");
  if (f->function_kind == FunctionKind::Constructor)
    return fail("in a constructor");
  if (f->function_kind == FunctionKind::Destructor)
    return fail("in a destructor");
  if (f->scope == &u.global_names && f->name && f->name->name == "main")
    return fail("in the 'main' function");
  if (const Specifiers *s = f->tree ? f->tree->specifiers : nullptr; s && (s->is_constexpr || s->is_consteval))
    fail(s->is_consteval ? "in a consteval function" : "in a constexpr function");
  if (u.init.containsAuto(f->type.element()))
    fail("in a function with a deduced return type");
  if (f->type->is_variadic)
    fail("in a varargs function");
  return is_valid;
}

NodeId Coroutines::handle(const Cx &cx, SourceLoc loc) {
  const hir::Coroutine &c = *cx.body().coroutine;
  Decl *const d = targetOf(u.lookup.inStd("coroutine_handle"));
  if (!d)
    return cx.fail(loc, "std::coroutine_handle type was not found; include <coroutine> before defining a coroutine");
  if (d->kind != DeclKind::Template || as<Tmpl>(d)->template_kind != Template::Class)
    return cx.fail(d->loc, "std::coroutine_handle isn't a class template");
  const TemplateArg arg = TemplateArg::ofType(c.promise->type.unqualified());
  const QualType type = u.templates.typeOf(cx, as<Tmpl>(*d), {&arg, 1}, loc);
  if (!type || !u.nodes.requireComplete(cx, type, loc,
                                        "this function cannot be a coroutine: missing definition of specialization"))
    return Bad;
  if (!hasMember(cx, type, "from_address", loc))
    return cx.failed() ? Bad : cx.fail(loc, "std::coroutine_handle must have a member named 'from_address'");
  return u.operators.callNamed(cx, type, NodeId::None, "from_address", {&c.frame, 1}, loc);
}

// The address of the frame that goes on, or a bool, or nothing.
NodeId Coroutines::suspend(const Cx &cx, QualType awaiter, NodeId object, SourceLoc loc) {
  const NodeId coroutine = handle(cx, loc);
  const NodeId e =
      coroutine == Bad ? Bad : u.operators.callNamed(cx, awaiter, object, "await_suspend", {&coroutine, 1}, loc);
  if (e == Bad)
    return Bad;
  const QualType type = cx.typeOf(e);
  const bool is_reference = cx.node(e).isLValue();
  if (!is_reference && type->isRecord() && u.nodes.requireComplete(cx, type, loc) &&
      hasMember(cx, type, "address", loc)) {
    const NodeId address =
        u.nodes.rvalue(cx, u.operators.callNamed(cx, type, u.init.materialize(cx, e, loc), "address", {}, loc));
    if (address == Bad || cx.typeOf(address)->isPointer())
      return address;
  }
  if (cx.failed())
    return Bad;
  if (!is_reference && (type->isVoid() || type->isBool()))
    return e;
  const Decl *const f = calledBy(cx, e);
  return cx.fail(f ? f->loc : loc, "return type of 'await_suspend' is required to be 'void' or 'bool' (have '" +
                                       u.print(f ? f->type.element() : type) + "')");
}

// `operators`: where operator co_await is looked up, or null.
NodeId Coroutines::awaitObject(const Cx &cx, NodeId e, const NameTree *operators, SourceLoc loc) {
  if (e == Bad)
    return Bad;
  NodeId args[] = {e};
  if (const NodeId r = u.overloading.overloadedOperator(cx.withOperators(operators), Tok::CoAwait, args, loc);
      r != NodeId::None)
    e = r;
  if (e == Bad || Nodes::isOpen(cx, e))
    return e;
  const QualType type = cx.typeOf(e);
  if (!type->isRecord())
    return cx.fail(loc, "member reference base type '" + u.print(type) + "' is not a structure or union");
  if (!u.nodes.requireComplete(cx, type, loc, "member access into incomplete type"))
    return Bad;
  AwaitInfo info{};
  info.awaiter = u.init.addressOfObject(cx, u.init.objectOf(cx, e, loc), loc);
  if (info.awaiter == Bad)
    return Bad;
  info.object = u.nodes.opaque(cx, cx.typeOf(info.awaiter), loc);
  cx.node(info.object).extra = 1;
  auto object = [&] { return u.nodes.dereference(cx, info.object, loc); };
  // Temporaries of the first two calls do not live until the coroutine is resumed.
  BodyState &state = *cx.state;
  const unsigned num_temporaries = std::exchange(state.num_temporaries, 0);
  const auto named_constants = std::exchange(state.named_constants, {});
  info.ready = u.init.fullExpression(
      cx, u.init.contextualBool(cx, u.operators.callNamed(cx, type, object(), "await_ready", {}, loc)));
  info.suspend = info.ready == Bad ? Bad : u.init.fullExpression(cx, suspend(cx, type, object(), loc));
  state.num_temporaries = num_temporaries, state.named_constants = named_constants;
  info.resume = info.suspend == Bad ? Bad : u.operators.callNamed(cx, type, object(), "await_resume", {}, loc);
  if (info.resume == Bad)
    return Bad;
  const Node resume = cx.node(info.resume);
  const NodeId r = u.nodes.add(cx, NodeKind::Await, resume.type, loc, NodeId(cx.body().awaits.push(info)));
  cx.node(r).flags = resume.flags & (Node::LValue | Node::XValue);
  return r;
}

NodeId Coroutines::await(const Cx &cx, const ExprTree &tree, SourceLoc loc) {
  if (!beginOutline(cx, loc) && !checkContext(cx, tree.op, loc))
    return Bad;
  NodeId e = u.exprs.check(cx, *tree.a());
  if (tree.op == Tok::CoAwait)
    e = u.operators.resolveName(cx, e);
  if (e == Bad)
    return Bad;
  const Variable *const promise = cx.body().coroutine->promise;
  if (!promise || Nodes::isOpen(cx, e))
    return u.nodes.open(cx, loc);
  if (tree.op == Tok::CoYield)
    e = callPromise(cx, "yield_value", {&e, 1}, loc);
  else if (hasMember(cx, promise->type, "await_transform", loc))
    e = callPromise(cx, "await_transform", {&e, 1}, loc);
  return cx.failed() ? Bad : awaitObject(cx, e, tree.name, loc);
}

NodeId Coroutines::coReturn(const Cx &cx, const ExprTree *value, SourceLoc loc) {
  if (!checkContext(cx, Tok::CoReturn, loc))
    return Bad;
  const NodeId e = value ? u.exprs.check(cx, *value) : NodeId::None;
  if (e == Bad)
    return Bad;
  if (!cx.body().coroutine->promise || (e != NodeId::None && Nodes::isOpen(cx, e)))
    return u.classes.statement(cx, NodeKind::CoReturn, loc, e);
  return returnToPromise(cx, e, loc);
}

NodeId Coroutines::returnToPromise(const Cx &cx, NodeId e, SourceLoc loc) {
  NodeId call;
  if (e == NodeId::None || cx.typeOf(e)->isVoid()) {
    call = callPromise(cx, "return_void", {}, loc);
    if (e != NodeId::None && call != Bad)
      call = u.nodes.add(cx, NodeKind::Comma, cx.typeOf(call), loc, e, call);
  } else {
    if (u.operators.movableVariable(cx, e))
      e = u.init.toXValue(cx, e, loc);
    call = callPromise(cx, "return_value", {&e, 1}, loc);
  }
  return u.classes.statement(cx, NodeKind::CoReturn, loc, u.init.fullExpression(cx, u.nodes.toVoid(cx, call)));
}

//===----------------------------------------------------------------------===//
// The promise
//===----------------------------------------------------------------------===//

// std::coroutine_traits<result, parameters...>::promise_type; null after an error. `params`: with the qualifiers of the
// declarations. `loc`: the first co_await.
QualType Coroutines::promiseType(const Cx &cx, const Fn &f, std::span<const QualType> params, SourceLoc loc) {
  Decl *const d = targetOf(u.lookup.inStd("coroutine_traits"));
  if (!d)
    return cx.fail(loc, "std::coroutine_traits type was not found; include <coroutine> before defining a coroutine"),
           QualType();
  if (d->kind != DeclKind::Template || as<Tmpl>(d)->template_kind != Template::Class)
    return cx.fail(d->loc, "std::coroutine_traits isn't a class template"), QualType();
  ArgList args{TemplateArg::ofType(f.type.element())};
  if (hasObject(f))
    args.push_back(TemplateArg::ofType(
        u.types.referenceTo(u.types.qualified(f.parent->type, f.type->method_quals), f.type->ref_qualifier == 2)));
  for (QualType p : params)
    args.push_back(TemplateArg::ofType(p));
  const QualType traits = u.templates.typeOf(cx, as<Tmpl>(*d), args, loc);
  if (!traits || !u.nodes.requireComplete(cx, traits, loc,
                                          "this function cannot be a coroutine: missing definition of specialization"))
    return {};
  auto fail = [&](std::string what) {
    if (!cx.failed())
      cx.fail(f.loc, "this function cannot be a coroutine: '" + std::move(what));
    return QualType();
  };
  Lookup::Found found;
  if (!u.lookup.findMembers(cx, as<Class>(*traits->record), u.lookup.special("promise_type"), found, loc))
    return {};
  const QualType type = found.empty() ? QualType() : u.type_trees.ofDecl(cx, targetOf(found[0]));
  if (!type)
    return fail(u.print(traits) + "' has no member named 'promise_type'");
  if (!type->isRecord())
    return fail(u.print(type) + "' is not a class");
  return u.nodes.tryComplete(type) ? type : fail(u.print(type) + "' is an incomplete type");
}

// The arguments for the constructor of the promise, and for operator new: what `params` are, behind *this.
bool Coroutines::nameParams(const Cx &cx, const Fn &f, std::span<Variable *const> params, SmallVector<NodeId> &out,
                            SourceLoc loc) {
  if (hasObject(f) && !f.parent->is_lambda)
    out.push_back(u.nodes.dereference(cx, u.classes.thisPointer(cx, loc), loc));
  for (const Variable *p : params)
    out.push_back(u.operators.nameVariable(cx, *p, loc));
  return std::ranges::find(out, Bad) == out.end();
}

Var *Coroutines::createPromise(const Cx &cx, QualType type, SourceLoc loc) {
  hir::Coroutine &c = *cx.body().coroutine;
  Var *const promise = u.init.createLocal(cx, type, u.lookup.special("__promise"), loc);
  c.promise = promise;
  c.frame = u.nodes.opaque(cx, u.types.pointerTo(u.types.voidType()), loc);
  return promise;
}

// The parser asks for a type while it reads the function.
bool Coroutines::beginOutline(const Cx &cx, SourceLoc loc) {
  if (cx.body().coroutine || !cx.env || cx.env->kind != Env::OfFrame || !cx.env->frame->is_outline)
    return false;
  const FunctionTree &tree = *cx.env->frame->tree;
  Decl *d = tree.symbol ? targetOf(u.lookup.entityOf(cx, *tree.symbol)) : nullptr;
  if (d && d->kind == DeclKind::Template)
    d = u.templates.typed(as<Tmpl>(*d)) ? as<Tmpl>(*d).function : nullptr;
  if (!d || d->kind != DeclKind::Function || !u.decls.typed(as<Fn>(*d)))
    return false;
  const Fn &f = as<Fn>(*d);
  SmallVector<QualType> params;
  for (size_t i = 0; i != std::min(f.type->params.size(), tree.params.size()); ++i)
    params.push_back(f.type->params[i].with(qualsOf(*tree.params[i])));
  const QualType type = promiseType(cx, f, params, loc);
  if (!type)
    return false;
  cx.body().coroutine = u.arena.create<hir::Coroutine>();
  createPromise(cx, type, loc);
  return true;
}

// co_await promise.initial_suspend(), or the same with final_suspend.
NodeId Coroutines::suspendAround(const Cx &cx, NodeId call, SourceLoc loc) {
  return u.init.fullExpression(cx, u.nodes.toVoid(cx, awaitObject(cx, call, nullptr, loc)));
}

bool Coroutines::begin(const Cx &cx, Fn &f, SourceLoc loc, std::vector<Variable *> &copies) {
  hir::Coroutine &c = *(cx.body().coroutine = u.arena.create<hir::Coroutine>());
  // Each co_await reports it.
  Errors quiet(u);
  Cx asking = cx;
  asking.errors = &quiet;
  if (!checkContext(asking, Tok::CoReturn, loc))
    return true;
  if (f.type->is_dependent || (hasObject(f) && f.parent->type->is_dependent))
    return true;
  SmallVector<NodeId> declarations;
  bool is_valid = true;
  for (Variable *p : f.params) {
    Var *const copy = u.init.createLocal(cx, p->type, p->name, p->loc);
    copy->function = &f;
    copies.push_back(copy);
    NodeId e = u.operators.nameVariable(cx, *p, f.loc);
    if (p->type->isRecord() || p->type->kind == TypeKind::RValueReference)
      e = u.init.toXValue(cx, e, f.loc);
    e = e == Bad ? Bad : u.init.fullExpression(cx, u.init.initializeDirect(cx, p->type, {&e, 1}, f.loc));
    if (e == Bad ||
        (p->type->isRecord() && !u.classes.useDestructor(cx, *p->type->record, f.loc, "variable of type"))) {
      is_valid = false;
      if (!cx.errors->goOn())
        return false;
      continue;
    }
    declarations.push_back(u.stmts.declareNode(cx, copy, e, p->loc));
  }
  c.params = u.arena.copy(std::span<const NodeId>(declarations));

  SmallVector<QualType> types;
  for (const Variable *p : f.params)
    types.push_back(p->type);
  const QualType type = promiseType(cx, f, types, loc);
  if (!type)
    return false;
  SmallVector<NodeId> args;
  if (!nameParams(cx, f, copies, args, loc))
    return false;
  NodeId value = Bad;
  if (!args.empty()) {
    Attempt attempt(cx);
    value = u.init.fullExpression(attempt.cx, u.init.initializeDirect(attempt.cx, type, args, f.loc));
    if (!attempt.keep())
      value = Bad;
  }
  if (value == Bad)
    value = u.init.fullExpression(cx, u.init.initializeDefault(cx, type, f.loc));
  if (value == Bad || !u.classes.useDestructor(cx, *type->record, f.loc, "variable of type"))
    return false;
  Var *const promise = createPromise(cx, type, f.loc);
  promise->function = &f;
  c.promise_declaration = u.stmts.declareNode(cx, promise, value, f.loc);

  if ((c.initial_suspend = suspendAround(cx, callPromise(cx, "initial_suspend", {}, f.loc), f.loc)) == Bad)
    return false;
  const NodeId last = callPromise(cx, "final_suspend", {}, f.loc);
  const bool throws = last != Bad && canThrow(cx, last);
  if ((c.final_suspend = suspendAround(cx, last, f.loc)) == Bad)
    return false;
  if (throws || canThrow(cx, c.final_suspend))
    return cx.failTo(f.loc, "the expression 'co_await __promise.final_suspend()' is required to be non-throwing");
  return is_valid;
}

//===----------------------------------------------------------------------===//
// Around the body
//===----------------------------------------------------------------------===//

bool Coroutines::allocation(const Cx &cx, const Fn &f, SourceLoc loc) {
  hir::Coroutine &c = *cx.body().coroutine;
  const QualType type = c.promise->type;
  const bool may_fail = c.failure != NodeId::None;
  const Identifier *const name = u.lookup.special("operator new");
  SmallVector<Decl *> found;
  const bool is_member = u.operators.findAllocation(cx, type, name, found, loc);
  SmallVector<NodeId> args{u.nodes.opaque(cx, u.types.sizeType(), loc)};
  Function *allocate = nullptr;
  if (is_member) {
    if (!nameParams(cx, f, f.params, args, loc))
      return false;
    // With the parameters, or without them.
    for (size_t count = args.size(); !allocate && count; count = count == 1 ? 0 : 1) {
      Attempt attempt(cx);
      args.resize(count);
      allocate = u.overloading.resolve(attempt.cx, found, NodeId::None, args, {}, false, name->name, loc);
    }
    if (!allocate)
      return cx.failTo(loc, "'operator new' provided by '" + u.print(type) +
                                "' is not usable with the function signature of '" + u.operators.nameOf(f) + "'");
  } else {
    if (may_fail) {
      Decl *const nothrow = targetOf(u.lookup.inStd("nothrow"));
      if (!nothrow)
        return cx.failTo(loc, "std::nothrow was not found; include <new> before defining a coroutine which uses "
                              "get_return_object_on_allocation_failure()");
      if (nothrow->kind != DeclKind::Variable)
        return cx.failTo(nothrow->loc, "std::nothrow must be a valid variable declaration");
      args.push_back(u.operators.nameVariable(cx, as<Var>(*nothrow), loc));
    }
    Attempt attempt(cx);
    allocate = u.overloading.resolve(attempt.cx, found, NodeId::None, args, {}, false, name->name, loc);
    if (!allocate)
      return cx.failTo(loc, "unable to find '::operator new(size_t, nothrow_t)' for '" + u.operators.nameOf(f) + "'");
  }
  SmallVector<NodeId> converted;
  if (!u.operators.noteUse(cx, *allocate, loc) || !u.init.convertArguments(cx, *allocate, args, converted, loc))
    return false;
  if (may_fail && !u.decls.isNoexcept(*allocate))
    return cx.failTo(allocate->loc, "'operator new' is required to have a non-throwing noexcept specification when the "
                                    "promise type declares 'get_return_object_on_allocation_failure()'");
  c.allocate = allocate;
  c.placement = u.arena.copy(std::span<const NodeId>(converted).subspan(1));
  unsigned flags = 0;
  c.deallocate = u.operators.findDelete(cx, type, false, false, flags, loc, /*may_destroy=*/false, /*is_frame=*/true);
  c.frees_with_size = flags & DeleteSized;
  return c.deallocate || (!cx.failed() && cx.failTo(loc, "no suitable 'operator delete' for '" + u.print(type) + "'"));
}

// What the function returns when the coroutine is suspended first, or has no frame.
bool Coroutines::returnObject(const Cx &cx, const Fn &f, SourceLoc loc) {
  hir::Coroutine &c = *cx.body().coroutine;
  const QualType result = f.type.element();
  const NodeId object = callPromise(cx, "get_return_object", {}, loc);
  if (object == Bad)
    return false;
  if (result->isVoid()) {
    c.return_object = u.init.fullExpression(cx, u.nodes.toVoid(cx, object));
  } else if (cx.typeOf(object)->isVoid() || u.overloading.isSame(cx.typeOf(object), result)) {
    c.result = u.stmts.returnValue(cx, object, loc);
  } else {
    const QualType type = u.init.decltypeOf(cx, object);
    SmallVector<NodeId> declaration;
    const Var *const v = type ? u.stmts.declareHidden(cx, type, object, loc, declaration) : nullptr;
    if (!v || (type->isRecord() && !u.classes.useDestructor(cx, *type->record, loc, "variable of type")))
      return false;
    c.return_object = declaration[0];
    c.result = u.stmts.returnValue(cx, u.operators.nameVariable(cx, *v, loc), loc);
  }
  constexpr std::string_view on_failure = "get_return_object_on_allocation_failure";
  const QualType type = c.promise->type;
  if (anyBad(c.return_object, c.result))
    return false;
  Lookup::Found found;
  if (!u.lookup.findMembers(cx, as<Class>(*type->record), u.lookup.special(on_failure), found, loc))
    return false;
  if (found.empty())
    return true;
  const Decl &d = *targetOf(found[0]);
  if (d.kind != DeclKind::Function || !as<Function>(d).is_static_member)
    return cx.failTo(d.loc,
                     "'" + u.print(type) + "': '" + std::string(on_failure) + "()' must be a static member function");
  c.failure = u.stmts.returnValue(cx, u.operators.callNamed(cx, type, NodeId::None, on_failure, {}, loc), loc);
  return c.failure != Bad;
}

// Whether a call in the expression may throw. As in clang, those in its arguments do not count.
bool Coroutines::canThrow(const Cx &cx, NodeId e) {
  const Node n = cx.node(e);
  if (u.classes.canThrow(cx.body(), n))
    return true;
  if (n.is(NodeKind::Call) || n.is(NodeKind::Construct))
    return !u.operators.isDestroyedQuietly(cx, e);
  bool throws = false;
  hir::forEachOperand(cx.body(), n, [&](NodeId operand) { throws |= canThrow(cx, operand); });
  return throws;
}

NodeId Coroutines::finish(const Cx &cx, const Fn &f, NodeId body) {
  hir::Coroutine &c = *cx.body().coroutine;
  if (!c.promise || body == Bad)
    return body;
  const SourceLoc loc = f.loc;
  const QualType type = c.promise->type;
  const bool has_exceptions = u.options.exceptions;
  const bool has_handler = hasMember(cx, type, "unhandled_exception", loc);
  if (!has_handler && has_exceptions)
    return cx.fail(loc, "'" + u.print(type) + "' is required to declare the member 'unhandled_exception()'");
  if (has_exceptions && (c.unhandled_exception = u.init.fullExpression(
                             cx, u.nodes.toVoid(cx, callPromise(cx, "unhandled_exception", {}, loc)))) == Bad)
    return Bad;

  const bool has_void = hasMember(cx, type, "return_void", loc), has_value = hasMember(cx, type, "return_value", loc);
  if (has_void && has_value)
    return cx.fail(loc,
                   "the coroutine promise type '" + u.print(type) + "' declares both 'return_value' and 'return_void'");
  if (!has_value)
    c.fallthrough =
        has_void ? returnToPromise(cx, NodeId::None, loc) : u.classes.statement(cx, NodeKind::CoReturn, loc);
  if (c.fallthrough == Bad || !returnObject(cx, f, loc) || !allocation(cx, f, loc))
    return Bad;
  return u.classes.statement(cx, NodeKind::CoroutineBody, loc, body);
}
} // namespace lamvil::front
