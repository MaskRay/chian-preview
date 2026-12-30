//===- CXXExpressions.cpp - Names, calls and operators of C++ -------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Variables
//===----------------------------------------------------------------------===//

bool Parser::isInLambda() const {
  return function && function->parent && function->parent->is_lambda && function->special == SpecialMember::None;
}

// The captures of the lambda whose body is read.
std::span<const Capture> Parser::currentCaptures() const {
  if (lambda && lambda->record == function->parent)
    return lambda->captures;
  return function->parent->captures;
}

// The member of the lambda's object that has the capture.
NodeId Parser::captureObject(const Capture &c, SourceLoc loc) {
  NodeId closure;
  if (function->hasExplicitObject()) {
    closure = nameVariable(*function->params[0], loc);
    if (typeOf(closure)->isRecord() && typeOf(closure)->record != function->parent)
      closure = toBase(closure, *function->parent, loc);
  } else {
    closure = dereference(
        add(NodeKind::Load, function->this_param->type.unqualified(), loc, reference(function->this_param, loc)), loc);
  }
  return memberOf(closure, *c.field, loc);
}

// The type of a variable of another function as the code in `context` sees it.
static QualType objectType(const Variable &v) { return v.type->isReference() ? v.type.element() : v.type; }

QualType Parser::typeInContext(const Variable &v, const ParseContext &context) {
  const QualType own = objectType(v);
  const Lambda *l = context.lambda;
  if (!l || !context.function || l->record != context.function->parent || v.function == context.function)
    return own;
  return typeInLambda(v, *l, l->record->call_operator->type->method_quals & QualType::Const);
}

// `is_const`: the operator of the lambda cannot change what is captured by copy.
QualType Parser::typeInLambda(const Variable &v, const Lambda &l, bool is_const) {
  for (const Capture &c : l.captures)
    if (c.variable == &v)
      return c.field->type->isReference() ? c.field->type.element()
                                          : types.qualified(c.field->type, is_const ? QualType::Const : 0u);
  if (!l.captures_by_copy)
    return typeInContext(v, *l.outer);
  return is_const ? types.qualified(objectType(v), QualType::Const) : objectType(v);
}

// `type`: that of the member.
Capture &Parser::addCapture(const Variable *v, QualType type, SourceLoc loc) {
  if (v && isVariablyModified(v->type))
    unsupported(loc, "capture of a variable array");
  Field *f = create<Field>(DeclKind::Field, loc, v && v->name ? v->name : specialName("this"), type);
  f->scope = &lambda->record->members;
  f->access = Access::Private;
  lambda->captures.push_back({v, f, !v});
  lambda->inits.push_back(NodeId::None);
  return lambda->captures.back();
}

NodeId Parser::captureVariable(const Variable &v, SourceLoc loc) {
  for (const Capture &c : currentCaptures())
    if (c.variable == &v)
      return captureObject(c, loc);
  if (v.alias != NodeId::None && !v.is_binding)
    return cloneAlias(*v.body, v.alias, loc);
  if (!lambda || lambda->record != function->parent || (!lambda->captures_by_copy && !lambda->captures_by_reference)) {
    fail(loc, "variable '" + std::string(v.name ? v.name->name : "") +
                  "' cannot be implicitly captured in a lambda with no capture-default specified");
    return errorNode(loc);
  }
  // A copy has the type of the variable, not that of the member of a lambda around it.
  QualType type = lambda->captures_by_reference ? typeInContext(v, *lambda->outer) : objectType(v);
  if (lambda->captures_by_reference || type->isFunction())
    type = types.referenceTo(type, false);
  return captureObject(addCapture(&v, type, loc), loc);
}

// The node, a constant of an enclosing function, becomes the member of the lambda that captures it.
void Parser::captureConstant(NodeId e) {
  std::erase(named_constants, e);
  if (failed() || uint32_t(e) >= body->nodes.size())
    return;
  const Node n = node(e);
  if (!n.is(NodeKind::DeclRef) || n.decl->kind != DeclKind::Variable)
    return;
  const auto &v = static_cast<const Variable &>(*n.decl);
  if (v.function == function)
    return;
  if (!isInLambda())
    return fail(n.loc, "reference to local variable '" + std::string(v.name ? v.name->name : "") +
                           "' declared in enclosing function");
  const NodeId object = captureVariable(v, n.loc);
  if (!failed())
    node(e) = Node(node(object));
}

// At the end of a full expression: constants whose value was not read are used as objects.
void Parser::captureConstants() {
  while (!named_constants.empty() && !failed())
    captureConstant(named_constants.front());
}

// The value that `load` reads if that is a part of a constant of an enclosing function.
NodeId Parser::readConstant(NodeId load) {
  NodeId root = node(load).a;
  while (!node(root).is(NodeKind::DeclRef)) {
    const Node &n = node(root);
    if (!n.is(NodeKind::Member) && !n.is(NodeKind::Deref) && !n.is(NodeKind::PointerAdd) && !n.is(NodeKind::Decay) &&
        !n.is(NodeKind::MemberAccess) && !n.is(NodeKind::ToBase))
      return load;
    root = n.a;
  }
  if (std::find(named_constants.begin(), named_constants.end(), root) == named_constants.end())
    return load;
  const SourceLoc loc = locOf(load);
  ConstantValue value;
  bool is_known = evaluate(*body, load, value) && value.kind != ConstantValue::Complex;
  // A string can be a node of the other body.
  if (is_known && value.isBase())
    value = {}, is_known = interpreter.evaluate(*body, load, value) && !failed() && settle(*body, value);
  if (is_known) {
    std::erase(named_constants, root);
    return constantNode(value, typeOf(load), loc);
  }
  // Which part it is depends on an index: the function gets a copy of the object.
  auto &v = const_cast<Variable &>(static_cast<const Variable &>(*node(root).decl));
  ConstantObject *o = failed() || !v.type->isAggregate() ? nullptr : interpreter.constantVariable(v);
  const NodeId init = o && !failed() ? objectNode(*o, v.type, loc) : NodeId::None;
  if (init == NodeId::None)
    return load;
  std::erase(named_constants, root);
  auto *copy = create<Variable>(DeclKind::Variable, loc, v.name, v.type);
  copy->linkage = Linkage::None;
  copy->attrs.ownRare(arena).asm_name = "__const";
  copy->is_constexpr = copy->is_defined = true;
  copy->function = function;
  copy->body = body;
  copy->init = init;
  node(root).decl = copy;
  return load;
}

QualType Parser::thisTypeIn(const ParseContext &c) {
  if (c.function && c.function->parent && c.function->parent->is_lambda) {
    const bool is_open = c.lambda && c.lambda->record == c.function->parent;
    for (const Capture &capture : is_open ? std::span<const Capture>(c.lambda->captures) : c.function->parent->captures)
      if (const QualType type = capture.field->type; capture.is_this)
        // [*this] has the object itself.
        return type->isPointer()
                   ? type
                   : types.pointerTo(types.qualified(type, c.function->type->method_quals & QualType::Const));
    return is_open ? thisTypeIn(*c.lambda->outer) : QualType();
  }
  if (c.function && c.function->this_param)
    return c.function->this_param->type;
  if (c.initialized_object != NodeId::None)
    return (*c.body)[c.initialized_object].type;
  return c.this_type;
}

// this in the body of a lambda.
NodeId Parser::captureThis(SourceLoc loc) {
  const Capture *found = nullptr;
  for (const Capture &c : currentCaptures())
    if (c.is_this)
      found = &c;
  if (!found) {
    const QualType type = thisTypeIn(*this);
    const bool is_possible =
        lambda && lambda->record == function->parent && (lambda->captures_by_copy || lambda->captures_by_reference);
    // Only its type matters.
    if (is_unevaluated)
      return type ? opaque(type, loc) : errorNode(loc);
    if (!type || !is_possible) {
      fail(loc, "'this' cannot be implicitly captured in this context");
      return errorNode(loc);
    }
    found = &addCapture(nullptr, type, loc);
  }
  NodeId object = captureObject(*found, loc);
  // [*this] has the object itself.
  return found->field->type->isPointer() ? rvalue(object) : addressOfObject(object, loc);
}

// The expression that a name stands for, in the body that is read now.
NodeId Parser::cloneAlias(const Body &from, NodeId id, SourceLoc loc) {
  Node n = from[id];
  if (n.is(NodeKind::DeclRef))
    return n.decl->type->isReference() ? node(nameVariable(static_cast<const Variable &>(*n.decl), loc)).a
                                       : nameVariable(static_cast<const Variable &>(*n.decl), loc);
  if (n.is(NodeKind::Load) && from[n.a].is(NodeKind::DeclRef) && n.type->isReference()) {
    // What a reference refers to, whatever captured it.
    NodeId object = nameVariable(static_cast<const Variable &>(*from[n.a].decl), loc);
    return failed() ? object : cast(addressOfObject(object, loc), n.type);
  }
  if (n.a != NodeId::None && !n.is(NodeKind::IntConst))
    n.a = cloneAlias(from, n.a, loc);
  if (n.is(NodeKind::PointerAdd))
    n.b = cloneAlias(from, n.b, loc);
  n.loc = loc;
  return body->nodes.push(n);
}

// The node for a structured binding says so: decltype does not see the member.
NodeId Parser::nameBinding(const Variable &v, SourceLoc loc) {
  const NodeId e = cloneAlias(*v.body, v.alias, loc);
  if (v.is_binding && !failed())
    node(e).flags |= Node::Binding;
  return e;
}

// Whether the address of the entity is a constant.
static bool isStatic(const Decl &d) {
  return d.kind != DeclKind::Variable ||
         (!static_cast<const Variable &>(d).is_local && static_cast<const Variable &>(d).tls == TLSKind::None);
}

// The object that a variable is or refers to.
NodeId Parser::nameVariable(const Variable &cv, SourceLoc loc) {
  Variable &v = const_cast<Variable &>(cv);
  if (ConstantValue value; unusable && !is_unevaluated && std::ranges::find(*unusable, &v) != unusable->end() &&
                           (v.is_parameter || !(v.is_constexpr || constantOf(v, value)))) {
    const std::string name = "'" + std::string(v.name->name) + "'";
    fail(loc, "default argument references " +
                  (v.is_parameter ? "parameter " + name : "local variable " + name + " of enclosing function"));
    return errorNode(loc);
  }
  if (containsAuto(v.type) || (v.type->kind == TypeKind::TemplateId && v.init_token)) {
    ensureInitializer(v);
    if (!failed() && containsAuto(v.type))
      fail(loc, "variable '" + std::string(v.name->name) +
                    "' declared with deduced type cannot appear in its own initializer");
    if (failed())
      return errorNode(loc);
  }
  // The bound of an array may be with its definition outside of the class template, or in the initializer.
  if (v.type->isArray() && v.type->is_unbounded && !is_signature) {
    if (v.is_static_member)
      findInitializer(v);
    else if (v.instance && v.init_token)
      ensureInitializer(v);
  }
  const bool is_of_function = v.is_local || v.is_parameter || v.alias != NodeId::None;
  bool is_named_constant = false;
  if (is_of_function && v.function && v.function != function && !is_unevaluated && !is_discarded) {
    ConstantValue value;
    if (v.type->isReference() && v.init != NodeId::None &&
        Evaluator(*v.body, checks_overflow).evaluate(v.init, value) && value.decl && isStatic(*value.decl))
      return referTo(constantNode(value, v.type, loc), loc);
    if (!constantOf(v, value) && !(v.is_constexpr && v.type->isAggregate() && !failed())) {
      if (failed())
        return errorNode(loc);
      if (isInLambda())
        return captureVariable(v, loc);
      if (function || initialized_object == NodeId::None) {
        fail(loc, "reference to local variable '" + std::string(v.name ? v.name->name : "") +
                      "' declared in enclosing function");
        return errorNode(loc);
      }
    } else {
      is_named_constant = isInLambda() || function;
    }
  } else if (is_of_function && isInLambda() && v.function != function) {
    // sizeof reads the bounds.
    if (isVariablyModified(v.type)) {
      unsupported(loc, "capture of a variable array");
      return errorNode(loc);
    }
    // A template argument reads the constant itself.
    for (const Capture &c : currentCaptures())
      if (c.variable == &v && !(is_template_arg && v.is_constexpr) &&
          (function->this_param || function->hasExplicitObject()))
        return captureObject(c, loc);
  }
  if (v.alias != NodeId::None)
    return nameBinding(v, loc);
  NodeId e = reference(&v, loc);
  if (is_named_constant)
    named_constants.push_back(e);
  return v.type->isReference() ? referTo(add(NodeKind::Load, v.type, loc, e), loc) : e;
}

//===----------------------------------------------------------------------===//
// Access
//===----------------------------------------------------------------------===//

static bool isFriend(const Record &r, const Decl *d) {
  return d && std::find(r.friends.begin(), r.friends.end(), d) != r.friends.end();
}

// Whether code of the class or function may use members of `owner` with the access.
static bool hasAccess(const Record &owner, Access access, const DeclScope *s, const Function *f) {
  for (; s; s = s->parent) {
    if (s->kind != DeclScope::Class)
      continue;
    const Record &r = *static_cast<const Record *>(s->owner);
    if (&r == &owner || isFriend(owner, &r) || (r.instance && isFriend(owner, r.instance->from)) ||
        (r.member_of && isFriend(owner, r.member_of)))
      return true;
    if (access == Access::Protected && isDerivedFrom(r, owner))
      return true;
    if (r.function && r.function != f && hasAccess(owner, access, nullptr, r.function))
      return true;
  }
  if (!f)
    return false;
  // The friend can be a member of all classes made from a template.
  if (const Instance *i = f->parent ? f->parent->instance : nullptr)
    for (const Decl *d : owner.friends)
      if (d->kind == DeclKind::Using && d->name == f->name && static_cast<const UsingDecl *>(d)->target == i->from)
        return true;
  if (isFriend(owner, f) || (f->instance && isFriend(owner, f->instance->from)))
    return true;
  return f->parent && hasAccess(owner, access, &f->parent->members, nullptr);
}

// Whether the code here may use members of the class with the access.
bool Parser::mayAccess(const Record &owner, Access access) {
  if (ignores_access || hasAccess(owner, access, names, function) || (substituted && isFriend(owner, substituted)))
    return true;
  for (const Lambda *l = lambda; l; l = l->outer->lambda)
    if (hasAccess(owner, access, l->outer->names, l->outer->function))
      return true;
  return false;
}

// Whether an implicit conversion to the base is allowed; casts of C do not ask.
bool Parser::checkBaseAccess(const Record &derived, const Record &base, SourceLoc loc) {
  auto find = [&](auto &self, const Record &r) -> bool {
    if (&r == &base)
      return true;
    for (const BaseClass &b : r.bases)
      if (isDerivedFrom(*b.record, base) || b.record == &base)
        if ((b.access == Access::Public || mayAccess(r, b.access)) && self(self, *b.record))
          return true;
    return false;
  };
  if (ignores_base_access || failed() || &derived == &base || !isDerivedFrom(derived, base) || find(find, derived))
    return true;
  fail(loc, "cannot cast '" + print(derived.type) + "' to its private base class '" + print(base.type) + "'");
  return false;
}

// Whether one of the declarations in the chain names `d`.
static bool namesDecl(const Decl *chain, const Decl &d) {
  const Instance *instance = d.kind == DeclKind::Function ? static_cast<const Function &>(d).instance : nullptr;
  for (; chain; chain = chain->next)
    if (chain == &d || (instance && chain == instance->from) ||
        (chain->kind == DeclKind::Using && namesDecl(static_cast<const UsingDecl *>(chain)->target, d)))
      return true;
  return false;
}

// Whether code here may use the member `d` of `owner` by the name of the class `r`.
// `access`: that of the member in this class; Private in one of its bases is None.
bool Parser::mayUseMember(const Record &r, const Decl &d, const Record &owner, std::optional<Access> &access) {
  access.reset();
  for (const Decl *u = find(r.members, d.name); u; u = u->next)
    if (const auto &named = static_cast<const UsingDecl &>(*u);
        u->kind == DeclKind::Using && (named.is_single ? targetOf(named.target) == &d : namesDecl(named.target, d)))
      access = u->access;
  if (access || &r == &owner) {
    access = access.value_or(d.access);
    return *access == Access::Public || mayAccess(r, *access);
  }
  for (const BaseClass &b : r.bases) {
    if (b.record != &owner && !isDerivedFrom(*b.record, owner))
      continue;
    std::optional<Access> inner;
    if (mayUseMember(*b.record, d, owner, inner) && (b.access == Access::Public || mayAccess(r, b.access)))
      return true;
    if (inner && *inner != Access::Private)
      access = std::max(b.access, *inner);
    if (access && *access != Access::Public && mayAccess(r, *access))
      return true;
  }
  return false;
}

// As messages have it.
std::string Parser::nameOf(const Decl &d) {
  const auto &f = static_cast<const Function &>(d);
  if (d.kind == DeclKind::Function && f.function_kind == FunctionKind::Conversion)
    return "operator " + print(f.type.element());
  if (d.kind == DeclKind::Function && f.function_kind == FunctionKind::Constructor && f.parent && f.parent->name)
    return std::string(f.parent->name->name);
  return std::string(d.name ? d.name->name : "");
}

// `naming`: the class that the member was looked up in, if that is known.
bool Parser::checkAccess(const Decl &d, SourceLoc loc, const Record *naming) {
  // An inherited constructor has the access of that of the base.
  if (d.kind == DeclKind::Function && static_cast<const Function &>(d).inherited) {
    const Function &from = *static_cast<const Function &>(d).inherited;
    return (from.access == Access::Protected && d.scope && d.scope->kind == DeclScope::Class &&
            hasAccess(*static_cast<const Record *>(d.scope->owner), Access::Protected, names, function)) ||
           checkAccess(from, loc);
  }
  if (!d.scope || d.scope->kind != DeclScope::Class)
    return true;
  const Record &owner = *static_cast<const Record *>(d.scope->owner);
  const bool has_path = naming && naming != &owner && isDerivedFrom(*naming, owner);
  if (d.access == Access::Public && !(has_path && naming->has_hidden_base))
    return true;
  if (owner.is_lambda || !(owner.is_complete || owner.has_names))
    return true;
  std::optional<Access> access;
  if (has_path ? mayUseMember(*naming, d, owner, access) : mayAccess(owner, d.access))
    return true;
  const std::string kind = access.value_or(d.access) == Access::Protected ? "protected" : "private";
  const std::string type = "'" + print(owner.type) + "'";
  const FunctionKind of =
      d.kind == DeclKind::Function ? static_cast<const Function &>(d).function_kind : FunctionKind::Plain;
  if (of == FunctionKind::Constructor || of == FunctionKind::Destructor)
    fail(loc, "calling a " + kind + (of == FunctionKind::Constructor ? " constructor" : " destructor") + " of class " +
                  type);
  else
    fail(loc, "'" + nameOf(d) + "' is a " + kind + " member of " + type);
  return false;
}

// The first of the declarations of a name that means a type. `naming`: the class before "::".
void Parser::noteNamedType(const Decl *d, SourceLoc loc, const Record *naming) {
  while (d && !isTypeLikeDecl(targetOf(const_cast<Decl *>(d))) &&
         !(checks_types && trial_depth && targetOf(const_cast<Decl *>(d))->kind == DeclKind::EnumConstant)) {
    const Decl *x = targetOf(const_cast<Decl *>(d));
    if (x->kind == DeclKind::Template && !static_cast<const Template *>(x)->function)
      break;
    d = d->next;
  }
  if (!d || !d->scope || d->scope->kind != DeclScope::Class || failed())
    return;
  const Record &owner = *static_cast<const Record *>(d->scope->owner);
  for (const DeclScope *s = names; s && !naming; s = s->parent)
    if (s->kind == DeclScope::Class)
      if (const auto *r = static_cast<const Record *>(s->owner); r == &owner || isDerivedFrom(*r, owner))
        naming = r;
  if (d->access == Access::Public && !(naming && naming->has_hidden_base))
    return;
  if (named_types)
    return named_types->push_back({d, loc, naming});
  const Token *const here = t;
  if (trial_depth ? checks_types : function || outerDeclScope(names)->kind == DeclScope::Class)
    if (!checkAccess(*d, loc, naming))
      goOnAt(here);
}

// `entity`: the function or template that the declaration declares, or null.
void Parser::checkNamedTypes(Decl *entity) {
  if (!named_types || named_types->empty() || trial_depth)
    return;
  const std::vector<NamedType> list = std::exchange(*named_types, {});
  if (failed())
    return;
  Function *f = entity && entity->kind == DeclKind::Function ? static_cast<Function *>(entity) : nullptr;
  const Template *tmpl = entity && entity->kind == DeclKind::Template ? static_cast<Template *>(entity) : nullptr;
  if (tmpl && tmpl->function)
    f = tmpl->function;
  const NamesGuard guard(*this);
  if (entity && entity->scope && entity->scope->kind == DeclScope::Class)
    names = entity->scope;
  Function *const outer = std::exchange(function, f ? f : function);
  const Template *const outer_template = std::exchange(substituted, tmpl ? tmpl : substituted);
  const Token *const here = t;
  for (const NamedType &n : list)
    if (!checkAccess(*n.decl, n.loc, n.naming) && !goOnAt(here))
      break;
  function = outer, substituted = outer_template;
}

//===----------------------------------------------------------------------===//
// Names
//===----------------------------------------------------------------------===//

// A member as an object, or what it refers to.
NodeId Parser::memberOf(NodeId object, const Field &f, SourceLoc loc) {
  NodeId m = member(object, &f, loc);
  return f.type->isReference() ? referTo(add(NodeKind::Load, f.type, loc, m), loc) : m;
}

// `object`: of the class that has the field, of one derived from it, or around the union without a name with it.
NodeId Parser::accessField(NodeId object, const Field &f, SourceLoc loc) {
  const Record &owner = *static_cast<const Record *>(f.scope->owner);
  if (!node(object).isLValue())
    object = materialize(object, loc);
  if (typeOf(object)->record != &owner && !owner.name && owner.scope && owner.scope->kind == DeclScope::Class) {
    const Record &outer = *static_cast<const Record *>(owner.scope->owner);
    for (const Field *g : outer.fields)
      if (g->is_anonymous && g->type->record == &owner)
        object = accessField(object, *g, loc);
  }
  if (failed())
    return object;
  if (typeOf(object)->record != &owner)
    object = toBase(object, owner, loc);
  return failed() ? object : memberOf(object, f, loc);
}

NodeId Parser::overloadSet(Decl *d, NodeId object, const std::vector<TemplateArg> *args, unsigned flags,
                           SourceLoc loc) {
  uint32_t number = 0;
  if (args)
    number = body->template_args.push(arena.copy(std::span<const TemplateArg>(*args))) + 1;
  NodeId e = add(NodeKind::OverloadSet, types.get(TypeKind::Overload), loc, object, NodeId(number));
  node(e).decl = d;
  node(e).extra = flags;
  return e;
}

// Whether what follows uses the object that a name stands for.
static bool isPostfix(Tok k) {
  return k == Tok::LParen || k == Tok::LBracket || k == Tok::Dot || k == Tok::Arrow || k == Tok::PlusPlus ||
         k == Tok::MinusMinus;
}

NodeId Parser::memberConstant(const Decl &d, SourceLoc loc) {
  const Record *owner = static_cast<const Record *>(d.scope->owner);
  if (!owner->name && d.kind == DeclKind::Field && owner->scope && owner->scope->kind == DeclScope::Class) {
    unsupported(loc, "pointer to a member of an anonymous union");
    return errorNode(loc);
  }
  QualType type = types.memberPointerTo(d.type, owner->type);
  NodeId n = add(NodeKind::MemberConstant, type, loc, NodeId::None, NodeId(0));
  node(n).decl = &d;
  return n;
}

// `object`: what the member belongs to, or None. `is_operand`: after "&".
NodeId Parser::nameDecl(Decl *first, QualifiedName &q, NodeId object, bool is_operand, SourceLoc loc) {
  Decl *d = first;
  while (d && isTypeLikeDecl(d) && d->next)
    d = d->next;
  Decl *target = targetOf(d);
  const bool has_object = object != NodeId::None;
  auto with_object = [&](NodeId value) {
    if (!has_object || failed() || node(object).is(NodeKind::DeclRef) || is_unevaluated)
      return value;
    const Node v = node(value);
    NodeId r = add(NodeKind::Comma, v.type, loc, toVoid(object), value);
    node(r).flags = v.flags & (Node::LValue | Node::XValue);
    return r;
  };
  // The class in front of the name says which base is meant if there are more of them.
  auto to_named = [&](NodeId whole, const Decl &member) {
    const Record &from = *typeOf(whole)->record;
    if (!q.is_qualified || !q.scope || q.scope->kind != DeclScope::Class || member.scope->kind != DeclScope::Class)
      return whole;
    const Record &named = *static_cast<const Record *>(q.scope->owner);
    auto *owner = static_cast<const Record *>(member.scope->owner);
    while (!owner->name && owner->scope && owner->scope->kind == DeclScope::Class)
      owner = static_cast<const Record *>(owner->scope->owner);
    SmallVector<uint32_t> path;
    const bool is_ambiguous = &named != &from && isDerivedFrom(from, named) && findBasePath(from, *owner, path) > 1;
    return is_ambiguous ? toBase(whole, named, loc) : whole;
  };
  const Record *naming = has_object ? typeOf(object)->record
                         : q.is_qualified && q.scope && q.scope->kind == DeclScope::Class
                             ? static_cast<const Record *>(q.scope->owner)
                             : nullptr;
  switch (target->kind) {
  case DeclKind::EnumConstant:
    if (!checkAccess(*target, loc, naming))
      return errorNode(loc);
    return with_object(constant(static_cast<EnumConstant *>(target)->value, target->type, loc));
  case DeclKind::Value:
    return valueOfArgument(static_cast<ValueDecl *>(target)->arg, loc);
  case DeclKind::Variable:
    if (!checkAccess(*target, loc, naming))
      return errorNode(loc);
    if (static_cast<Variable &>(*target).is_repeated) {
      fail(loc, "ambiguous reference to placeholder '_', which is defined multiple times");
      return errorNode(loc);
    }
    return with_object(nameVariable(static_cast<Variable &>(*target), loc));
  case DeclKind::Field: {
    const Field &f = static_cast<Field &>(*target);
    const Record &owner = *static_cast<const Record *>(f.scope->owner);
    if (!checkAccess(f, loc, naming))
      return errorNode(loc);
    if (has_object)
      return accessField(to_named(object, f), f, loc);
    if (is_operand && q.is_qualified && !isPostfix(t->kind))
      return memberConstant(f, loc);
    const QualType this_type_here = thisTypeIn(*this);
    const Record *own = this_type_here ? this_type_here.element()->record : nullptr;
    const Record *named = &owner;
    while (named != own && !named->name && named->scope && named->scope->kind == DeclScope::Class)
      named = static_cast<const Record *>(named->scope->owner);
    if (own && (own == named || isDerivedFrom(*own, *named)))
      return accessField(to_named(thisObject(loc), f), f, loc);
    if (is_unevaluated && has_no_this &&
        !complain(loc, "'this' cannot be implicitly used in a static member function declaration"))
      return errorNode(loc);
    if (is_unevaluated || member_without_object) {
      if (member_without_object && !is_unevaluated)
        *member_without_object = loc;
      // sizeof(S::x)
      NodeId any = opaque(types.pointerTo(named->type), loc);
      return accessField(dereference(any, loc), f, loc);
    }
    fail(loc, "invalid use of non-static data member '" + nameOf(f) + "'");
    return errorNode(loc);
  }
  case DeclKind::Template: {
    auto &tmpl = static_cast<Template &>(*target);
    if (tmpl.template_kind == Template::Variable || tmpl.template_kind == Template::Concept) {
      if (!q.has_args) {
        fail(loc, "use of template '" + std::string(tmpl.name->name) + "' requires template arguments");
        return errorNode(loc);
      }
      if (tmpl.template_kind == Template::Concept)
        return constant(isSatisfied(tmpl, q.args, loc), types.get(TypeKind::Bool), loc);
      Variable *v = variableOfTemplate(tmpl, q.args, loc);
      return v && !failed() ? with_object(nameVariable(*v, loc)) : errorNode(loc);
    }
    if (tmpl.template_kind != Template::Function)
      break;
    [[fallthrough]];
  }
  case DeclKind::Function: {
    unsigned flags = q.is_qualified ? unsigned(Qualified) : 0;
    if (!has_object && target->scope && target->scope->kind == DeclScope::Class) {
      std::vector<Decl *> all;
      collectOverloads(d, all);
      const auto num_static = std::ranges::count_if(all, [](const Decl *x) {
        const Function *f = x->kind == DeclKind::Template ? static_cast<const Template *>(x)->function
                                                          : static_cast<const Function *>(x);
        return f->is_static_member && !f->hasExplicitObject();
      });
      const QualType type = thisTypeIn(*this);
      const Record *own = type ? type.element()->record : nullptr;
      const Record *owner = static_cast<const Record *>(target->scope->owner);
      if (num_static != ptrdiff_t(all.size()) && own && (own == owner || isDerivedFrom(*own, *owner)) &&
          !(is_operand && q.is_qualified && !isPostfix(t->kind))) {
        // What is called decides whether a lambda captures this.
        object = to_named(num_static && isInLambda() ? dereference(opaque(type, loc), loc) : thisObject(loc), *target);
        flags |= ImplicitObject;
      }
    } else if (has_object) {
      object = to_named(object, *target);
    }
    // The access is that in the class of the name.
    if (!has_object && object == NodeId::None && naming && d->scope != q.scope &&
        (d->access != Access::Public || naming->has_hidden_base)) {
      auto *u = create<UsingDecl>(DeclKind::Using, loc, d->name, {});
      u->target = d, u->scope = q.scope, u->access = d->access;
      d = u;
    }
    return overloadSet(d, object, q.has_args ? &q.args : nullptr, flags, loc);
  }
  default:
    break;
  }
  fail(loc, "unexpected type name '" + std::string(d->name ? d->name->name : "") + "': expected expression");
  return errorNode(loc);
}

NodeId Parser::parseNameCXX() {
  const bool is_operand = std::exchange(is_address_operand, false);
  const SourceLoc loc = t->loc;
  QualifiedName q;
  if (!parseName(q))
    return errorNode(loc);
  // The types of the arguments may know a template with the name of what is no template here.
  if (at(Tok::Less) && !q.is_qualified && q.name && !q.has_args && options.lang.standard >= LangOptions::CXX20 &&
      (!q.decl || targetOf(q.decl)->kind == DeclKind::Function)) {
    q.has_args = parseTemplateArgs(q.args);
    if (!q.has_args)
      return errorNode(loc);
    if (!q.decl && at(Tok::LParen))
      return overloadSet(create<UsingDecl>(DeclKind::Using, loc, q.name, {}), NodeId::None, &q.args, 0, loc);
  }
  if (q.function_kind == FunctionKind::Conversion && q.decl) {
    const QualType object = thisTypeIn(*this);
    const Record *r = q.scope && q.scope->kind == DeclScope::Class ? static_cast<const Record *>(q.scope->owner)
                      : object                                     ? object.element()->record
                                                                   : nullptr;
    if (Decl *f = r ? findConversion(*r, q.type) : nullptr) {
      if (is_operand && q.is_qualified && !isPostfix(t->kind) && !f->next)
        return addressOfFunction(static_cast<Function &>(*targetOf(f)), AddressTaken | Qualified, loc);
      q.decl = f;
    }
  }
  if (q.decl)
    return nameDecl(q.decl, q, NodeId::None, is_operand, loc);
  const std::string name(q.name ? q.name->name : "");
  if (q.name && (!q.is_qualified || (q.scope && !q.scope->owner)))
    if (const uint16_t builtin = q.name->builtin; builtin && name.starts_with("__") && at(Tok::LParen)) {
      Function *f = builtinFunction(builtin, q.name, loc);
      return f ? reference(f, loc) : errorNode(loc);
    }
  if (!q.is_qualified && q.name) {
    // The types of the arguments may know it.
    if (at(Tok::LParen))
      return overloadSet(create<UsingDecl>(DeclKind::Using, loc, q.name, {}), NodeId::None, nullptr, 0, loc);
    if (name.starts_with("__builtin") || name.starts_with("__is_"))
      unsupported(loc, "'" + name + "'");
  }
  fail(loc, q.scope_type || q.scope ? "no member named '" + name + "' in '" +
                                          (q.scope_type     ? print(q.scope_type)
                                           : q.scope->owner ? qualifiedName(*q.scope->owner)
                                                            : "::") +
                                          "'"
                                    : "use of undeclared identifier '" + name + "'");
  return errorNode(loc);
}

//===----------------------------------------------------------------------===//
// Functions as values
//===----------------------------------------------------------------------===//

// A variable of a block that another "_" can follow.
bool Parser::isPlaceholder(const Decl &d) {
  if (d.kind != DeclKind::Variable || !d.name || d.name->name != "_")
    return false;
  const auto &v = static_cast<const Variable &>(d);
  return v.is_binding ? v.function != nullptr : v.is_local && !v.is_parameter && v.storage != Storage::Static;
}

// Something evaluated refers to the function.
void Parser::failDeleted(const Function &f, SourceLoc loc) {
  const std::string type = f.parent ? "'" + print(f.parent->type) + "'" : "";
  const bool is_implicit = f.is_implicit || f.is_defaulted;
  if (f.function_kind == FunctionKind::Constructor) {
    const char *const what = f.special == SpecialMember::DefaultConstructor ? "default "
                             : f.special == SpecialMember::CopyConstructor  ? "copy "
                             : f.special == SpecialMember::MoveConstructor  ? "move "
                                                                            : "";
    return fail(loc, "call to " + (is_implicit ? "implicitly-deleted " + std::string(what) : "deleted ") +
                         "constructor of " + type);
  }
  if (is_implicit && (f.special == SpecialMember::CopyAssignment || f.special == SpecialMember::MoveAssignment))
    return fail(loc, "object of type " + type + " cannot be assigned because its " +
                         (f.special == SpecialMember::CopyAssignment ? "copy" : "move") +
                         " assignment operator is implicitly deleted");
  if (f.function_kind == FunctionKind::Conversion)
    return fail(loc, "conversion function from " + type + " to '" + print(f.type.element()) +
                         "' invokes a deleted function");
  if (f.function_kind == FunctionKind::Operator && f.op == Tok::LParen)
    return fail(loc, "call to deleted function call operator in type " + type);
  if (f.function_kind == FunctionKind::Operator && f.op == Tok::Delete)
    return fail(loc, "attempt to use a deleted function");
  if (f.is_defaulted && f.function_kind == FunctionKind::Operator && isDefaultedComparison(f)) {
    const QualType p = f.type->params[0], object = p->isReference() ? p.element() : p;
    return fail(loc, "object of type '" + print(object.unqualified()) + "' cannot be compared because its '" +
                         nameOf(f) + "' is implicitly deleted");
  }
  if (f.function_kind == FunctionKind::Operator && f.op != Tok::New)
    return fail(loc, "overload resolution selected deleted operator '" + nameOf(f).substr(8) + "'");
  fail(loc, "call to deleted function '" + nameOf(f) + "'");
}

bool Parser::noteUse(Function &f, SourceLoc loc, const Record *naming) {
  if (f.is_deleted || (f.is_defaulted && f.special == SpecialMember::None && !comparesMembers(f))) {
    failDeleted(f, loc);
    return false;
  }
  deduceResult(f);
  // The lowering wants to know.
  if (!is_unevaluated && !failed())
    isNoexcept(f);
  return !failed() && checkAccess(f, loc, naming);
}

// A pointer to the function, or to the member.
NodeId Parser::addressOfFunction(Function &f, unsigned flags, SourceLoc loc) {
  if (f.is_deleted)
    fail(loc, "attempt to use a deleted function");
  if (failed() || !noteUse(f, loc))
    return errorNode(loc);
  if (f.parent && !f.is_static_member) {
    if ((flags & (AddressTaken | Qualified)) != (AddressTaken | Qualified) || (flags & Parenthesized)) {
      fail(loc, "reference to non-static member function must be called");
      return errorNode(loc);
    }
    return memberConstant(f, loc);
  }
  return add(NodeKind::Decay, types.pointerTo(f.type), loc, reference(&f, loc));
}

// The value of the name of one function.
NodeId Parser::functionValue(Function &f, unsigned flags, SourceLoc loc) {
  if (flags & AddressTaken)
    return addressOfFunction(f, flags, loc);
  if (!noteUse(f, loc))
    return errorNode(loc);
  if (f.parent && !f.is_static_member) {
    fail(loc, "reference to non-static member function must be called");
    return errorNode(loc);
  }
  return reference(&f, loc);
}

// The function that an overloaded name must stand for, as nothing says which one is meant.
NodeId Parser::resolveName(NodeId e) {
  const Node n = node(e);
  if (!n.is(NodeKind::OverloadSet))
    return e;
  Function *f = onlyFunction(e);
  if (f && !failed())
    return functionValue(*f, n.extra, n.loc);
  fail(n.loc, "reference to overloaded function could not be resolved; did you mean to call it?");
  return errorNode(n.loc);
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

// `callee`: a pointer to a function or a node for one of the virtual table. The arguments have their types already.
NodeId Parser::finishCall(NodeId callee, QualType type, std::span<const NodeId> args, SourceLoc loc) {
  const QualType result = type.element();
  if (!result->isVoid() && !result->isReference() && !is_unevaluated && !requireComplete(result, loc))
    return errorNode(loc);
  if (result->isRecord())
    completeRecord(*result->record);
  if (failed())
    return errorNode(loc);
  NodeId r = callNode(callee, result, args, loc);
  if (result->isRecord())
    node(r).type = result;
  return result->isReference() ? referTo(r, loc) : r;
}

// Whether a call has to be a constant here.
bool Parser::isImmediateCall(const Function &f) const {
  return f.is_consteval && !is_unevaluated && !is_immediate && !(function && function->is_consteval);
}

// `object`: None if the function has none. `args`: as written. `naming`: the class of the name without an object.
NodeId Parser::buildCall(Function &f, NodeId object, std::span<const NodeId> args, SourceLoc loc, bool is_qualified,
                         const Record *naming) {
  if (failed() || !noteUse(f, loc, object != NodeId::None ? typeOf(object)->record : naming))
    return errorNode(loc);
  std::vector<NodeId> converted;
  NodeId callee = NodeId::None;
  const bool has_this = f.parent && !f.is_static_member && f.function_kind != FunctionKind::Constructor;
  if (has_this) {
    if (object == NodeId::None) {
      fail(loc, "call to non-static member function '" + nameOf(f) + "' without an object argument");
      return errorNode(loc);
    }
    if (!node(object).isLValue())
      object = materialize(object, loc);
    // The dynamic type of an object that is named is known.
    const Node o = node(object);
    bool is_known = o.is(NodeKind::CompoundLiteral) || (o.is(NodeKind::DeclRef) && o.type->isRecord()) || f.is_final ||
                    f.parent->is_final;
    // A using-declaration can name one that another overrides.
    if (f.is_virtual && is_known && o.type->record != f.parent)
      is_known = overriderIn(*o.type->record, f) == &f;
    if (typeOf(object)->record != f.parent)
      object = toBase(object, *f.parent, loc);
    if (failed())
      return errorNode(loc);
    if (f.is_trivial && f.special != SpecialMember::None && f.function_kind != FunctionKind::Destructor &&
        isNoexcept(f)) {
      // An assignment copies the bytes.
      const QualType from = f.type->params[0]->isReference()
                                ? f.type->params[0]
                                : types.referenceTo(f.parent->type.with(QualType::Const), false);
      const NodeId value = bindReference(from, args[0], loc);
      if (failed())
        return errorNode(loc);
      noteDropped(f, loc);
      const NodeId bytes = add(NodeKind::Load, f.parent->type, loc, referTo(value, loc));
      const NodeId r = add(NodeKind::Assign, typeOf(object), loc, object, bytes);
      node(r).flags |= Node::LValue;
      return r;
    }
    converted.push_back(cast(addressOfObject(object, loc), types.pointerTo(objectOf(f))));
    if (f.is_virtual && !is_qualified && !is_known) {
      callee = add(NodeKind::VirtualCallee, types.pointerTo(f.type), loc);
      node(callee).decl = &f;
    }
  }
  convertArguments(f, args, converted, loc);
  if (failed())
    return errorNode(loc);
  if (callee == NodeId::None)
    callee = add(NodeKind::Decay, types.pointerTo(f.type), loc, reference(&f, loc));
  if (f.has_deduced_result)
    node(callee).type = types.pointerTo(f.type);
  NodeId r = finishCall(callee, f.type, converted, loc);
  if (failed() || !isImmediateCall(f))
    return r;
  const bool outer = std::exchange(interpreter.has_foreign_this, true);
  r = evaluateImmediate(r, loc);
  interpreter.has_foreign_this = outer;
  return r;
}

// Of one that was found in the class of the object, which it may not need or take as an argument.
NodeId Parser::callMember(Function &f, NodeId object, std::span<const NodeId> args, SourceLoc loc, bool is_qualified,
                          const Record *naming) {
  if (!f.is_static_member)
    return buildCall(f, object, args, loc, is_qualified);
  if (!f.hasExplicitObject() || object == NodeId::None)
    return buildCall(f, NodeId::None, args, loc, false, naming);
  std::vector<NodeId> all = {object};
  all.insert(all.end(), args.begin(), args.end());
  return buildCall(f, NodeId::None, all, loc);
}

// A pointer to a function, or an object of a class with operator().
NodeId Parser::callValue(NodeId callee, std::vector<NodeId> &args, SourceLoc loc) {
  const QualType type = typeOf(callee);
  if (type->isRecord()) {
    if (!requireComplete(type, loc))
      return errorNode(loc);
    std::vector<Decl *> found;
    if (Decl *d = lookupMember(*type->record, specialName("operator()")))
      collectOverloads(d, found);
    std::vector<Candidate> candidates;
    addCandidates(found, callee, args, {}, false, candidates);
    if (candidates.empty() && !failed()) {
      // It may convert to a pointer to a function.
      std::vector<Decl *> conversions;
      collectConversions(*type->record, conversions);
      for (Decl *d : conversions) {
        if (d->kind != DeclKind::Function)
          continue;
        auto &f = static_cast<Function &>(*d);
        QualType to = f.type.element();
        if (to->isReference())
          to = to.element();
        if (f.is_explicit || !((to->isPointer() && to.element()->isFunction()) || to->isFunction()) ||
            !satisfiesConstraints(f) || !objectConversion(callee, f))
          continue;
        NodeId pointer = buildCall(f, callee, {}, loc);
        return failed() ? pointer : callValue(pointer, args, loc);
      }
    }
    if (found.empty() && !failed()) {
      fail(loc, "type '" + print(type.unqualified()) + "' does not provide a call operator");
      return errorNode(loc);
    }
    Function *f = failed() ? nullptr : resolve(found, callee, args, {}, false, "operator()", loc);
    if (!f)
      return errorNode(loc);
    return callMember(*f, callee, args, loc);
  }
  const Node n = node(callee);
  // (object.*pointer)(args)
  const bool is_member = n.is(NodeKind::MemberAccess) && n.type->isFunction();
  std::vector<NodeId> converted;
  QualType f;
  if (is_member) {
    f = n.type;
    converted.push_back(n.a);
    callee = add(NodeKind::MemberCallee, types.pointerTo(f), loc, n.b);
  } else {
    callee = rvalue(callee);
    if (failed())
      return errorNode(loc);
    if (!typeOf(callee)->isPointer() || !typeOf(callee).element()->isFunction()) {
      fail(loc, "called object type '" + print(typeOf(callee)) + "' is not a function or function pointer");
      return errorNode(loc);
    }
    f = typeOf(callee).element();
  }
  const size_t num_params = f->params.size();
  if (args.size() < num_params || (args.size() > num_params && !f->is_variadic)) {
    fail(loc,
         "wrong number of arguments: expected " + std::to_string(num_params) + ", have " + std::to_string(args.size()));
    return errorNode(loc);
  }
  for (size_t i = 0; i != args.size() && !failed(); ++i)
    converted.push_back(i < num_params ? passedArgument(f->params[i], args[i]) : variadicArgument(args[i]));
  return failed() ? errorNode(loc) : finishCall(callee, f, converted, loc);
}

NodeId Parser::callCXX(NodeId callee, std::vector<NodeId> &args, SourceLoc loc) {
  if (failed())
    return errorNode(loc);
  const Node n = node(callee);
  if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Function && static_cast<const Function *>(n.decl)->builtin)
    return call(callee, args, loc);
  if (!n.is(NodeKind::OverloadSet))
    return callValue(callee, args, loc);
  Decl *first = const_cast<Decl *>(n.decl);
  std::vector<Decl *> found;
  collectOverloads(first, found);
  const bool is_member = !found.empty() && found[0]->scope && found[0]->scope->kind == DeclScope::Class;
  const bool is_block_external =
      !found.empty() && first->kind == DeclKind::Using && static_cast<const UsingDecl *>(first)->is_block_external;
  if (!(n.extra & (Qualified | Parenthesized | AddressTaken)) && !is_member && !is_block_external) {
    std::vector<Decl *> by_args;
    lookupByArguments(first->name, args, by_args);
    for (Decl *d : by_args)
      if (std::find(found.begin(), found.end(), targetOf(d)) == found.end())
        found.push_back(targetOf(d));
  }
  if (found.empty()) {
    if (first->name->name.starts_with("__builtin_"))
      return unsupported(loc, "'" + std::string(first->name->name) + "'"), errorNode(loc);
    fail(loc, "use of undeclared identifier '" + std::string(first->name->name) + "'");
    return errorNode(loc);
  }
  // Without arguments between <> it is still a template that is meant.
  static constexpr TemplateArg none;
  std::span<const TemplateArg> explicit_args;
  if (uint32_t(n.b)) {
    explicit_args = body->template_args[uint32_t(n.b) - 1];
    if (explicit_args.empty())
      explicit_args = {&none, 0};
  }
  Function *f = resolve(found, n.a, args, explicit_args, /*with_explicit=*/true, first->name->name, loc);
  if (!f)
    return errorNode(loc);
  if (f->builtin) {
    const uint32_t num_nodes = body->nodes.size(), num_read = num_initializers;
    std::vector<NodeId> copy = args;
    NodeId r = builtinCall(f->builtin, copy, loc);
    if (r != NodeId::None || failed())
      return r;
    if (num_read == num_initializers)
      body->nodes.shrink(num_nodes);
  }
  const Record *naming = is_member && first->scope && first->scope->kind == DeclScope::Class
                             ? static_cast<Record *>(first->scope->owner)
                             : nullptr;
  if ((n.extra & ImplicitObject) && isInLambda() && (!f->is_static_member || f->hasExplicitObject())) {
    NodeId object = n.a;
    while (!node(object).is(NodeKind::Opaque) && !node(object).is(NodeKind::Load))
      object = node(object).a;
    if (node(object).is(NodeKind::Opaque)) {
      const Node self = node(thisPointer(loc));
      node(object) = self;
    }
    if (failed())
      return errorNode(loc);
  }
  NodeId r = callMember(*f, n.a, args, loc, n.extra & Qualified, naming);
  if (!f->is_static_member || f->hasExplicitObject() || n.a == NodeId::None || (n.extra & ImplicitObject) || failed() ||
      is_unevaluated)
    return r;
  const Node v = node(r);
  if (node(n.a).is(NodeKind::DeclRef))
    return r;
  NodeId both = add(NodeKind::Comma, v.type, loc, toVoid(n.a), r);
  node(both).flags = v.flags & (Node::LValue | Node::XValue);
  return both;
}

//===----------------------------------------------------------------------===//
// Members
//===----------------------------------------------------------------------===//

// The parser is behind "." or "->".
NodeId Parser::parseMemberCXX(NodeId e, bool is_arrow) {
  const SourceLoc loc = t->loc;
  e = resolveName(e);
  if (is_arrow) {
    for (unsigned depth = 0; !failed() && typeOf(e)->isRecord(); ++depth) {
      if (depth == 100) {
        fail(loc, "circular pointer delegation");
        break;
      }
      if (!requireComplete(typeOf(e), loc))
        break;
      std::vector<Decl *> found;
      if (Decl *d = lookupMember(*typeOf(e)->record, specialName("operator->")))
        collectOverloads(d, found);
      if (found.empty()) {
        fail(loc, "member reference type '" + print(typeOf(e)) + "' is not a pointer; did you mean to use '.'?");
        break;
      }
      Function *f = resolve(found, e, {}, {}, false, "operator->", loc);
      if (!f)
        break;
      e = buildCall(*f, e, {}, loc);
    }
    if (!failed())
      e = dereference(rvalue(e), loc);
  }
  if (failed())
    return errorNode(loc);
  const QualType type = typeOf(e);
  if (type->isVector() && type->is_ext && at(Tok::Identifier)) {
    const Identifier *const name = t->ident;
    next();
    return vectorComponents(e, name, t[-1].loc);
  }
  if (!type->isRecord()) {
    // p->~T() does nothing but evaluate p.
    QualifiedName q;
    if (at(Tok::Identifier) || at(Tok::ColonColon)) {
      if (!parseScope(q))
        return errorNode(loc);
    }
    if (!at(Tok::Tilde)) {
      fail(loc, "member reference base type '" + print(type) + "' is not a structure or union");
      return errorNode(loc);
    }
    if (!parseName(q))
      return errorNode(loc);
    expect(Tok::LParen), expect(Tok::RParen);
    return toVoid(e);
  }
  // Signatures in a class can use the members before them.
  if (!type->record->is_being_defined && !requireComplete(type, loc, "member access into incomplete type"))
    return errorNode(loc);
  Record &r = *type->record;
  QualifiedName q;
  if (!at(Tok::Tilde)) {
    // The name is one of the class; what is before "::" may be one of the context.
    const Token *p = t;
    if (p->is(Tok::Template))
      ++p;
    const bool is_scope =
        p->is(Tok::ColonColon) || (p->is(Tok::Identifier) && p[1].is(Tok::ColonColon) && !lookupMember(r, p->ident));
    if (!is_scope)
      q.scope = &r.members;
    if (at(Tok::Template))
      next();
    if (!parseScope(q))
      return errorNode(loc);
    q.is_qualified |= is_scope;
  } else {
    q.scope = &r.members;
  }
  if (!parseName(q))
    return errorNode(loc);
  if (q.function_kind == FunctionKind::Destructor) {
    if (q.type && q.type->isRecord() && q.type->record != &r)
      e = toBase(e, *q.type->record, loc);
    expect(Tok::LParen), expect(Tok::RParen);
    return failed() ? e : destroyNode(e, q.is_qualified, loc);
  }
  if (q.function_kind == FunctionKind::Conversion && q.decl) {
    q.decl = findConversion(r, q.type);
    if (q.decl)
      return overloadSet(q.decl, e, nullptr, q.is_qualified ? unsigned(Qualified) : 0, loc);
  }
  if (!q.decl) {
    const std::string name = q.function_kind == FunctionKind::Conversion ? "operator " + print(q.type)
                                                                         : std::string(q.name ? q.name->name : "");
    fail(loc, "no member named '" + name + "' in '" + print(type) + "'");
    return errorNode(loc);
  }
  if (q.is_qualified && q.scope->kind == DeclScope::Class && q.scope->owner != &r &&
      !isDerivedFrom(r, *static_cast<Record *>(q.scope->owner))) {
    fail(loc, "'" + std::string(q.name->name) + "' is not a member of class '" + print(type) + "'");
    return errorNode(loc);
  }
  return nameDecl(q.decl, q, e, false, loc);
}

void Parser::noteDropped(const Function &f, SourceLoc loc) {
  if (is_unevaluated && !isNoexcept(f))
    node(add(NodeKind::Destroy, types.voidType(), loc)).decl = &f;
}

NodeId Parser::destroyNode(NodeId object, bool is_qualified, SourceLoc loc) {
  const Record &r = *typeOf(object)->record;
  if (!r.destructor)
    return toVoid(object);
  if (r.destructor->is_deleted)
    fail(loc, "attempt to use a deleted function");
  if (failed() || !checkAccess(*r.destructor, loc))
    return errorNode(loc);
  if (r.destructor->is_trivial) {
    noteDropped(*r.destructor, loc);
    return toVoid(object);
  }
  NodeId n = add(NodeKind::Destroy, types.voidType(), loc, object);
  node(n).decl = r.destructor;
  node(n).extra = r.destructor->is_virtual && !is_qualified && !r.is_final;
  return n;
}

//===----------------------------------------------------------------------===//
// Operators
//===----------------------------------------------------------------------===//

NodeId Parser::unaryCXX(Tok op, NodeId e, SourceLoc loc) {
  if (failed())
    return e;
  const Node n = node(e);
  if (op == Tok::Amp) {
    if (n.is(NodeKind::OverloadSet)) {
      node(e).extra |= AddressTaken;
      return e;
    }
    if (n.is(NodeKind::MemberConstant) && !(n.flags & Node::Paren))
      return e;
  } else {
    e = resolveName(e);
    if (failed())
      return e;
  }
  if (op != Tok::Real && op != Tok::Imag) {
    NodeId args[] = {e};
    if (NodeId r = overloadedOperator(op, args, loc); r != NodeId::None)
      return r;
    e = args[0];
  }
  if (failed())
    return e;
  if (op == Tok::Amp) {
    if (!node(e).isLValue() || node(e).isXValue()) {
      if (typeOf(e)->isFunction())
        return rvalue(e);
      fail(loc, "cannot take the address of an rvalue of type '" + print(typeOf(e)) + "'");
      return errorNode(loc);
    }
    if (typeOf(e)->isFunction())
      return rvalue(e);
    return addressOfObject(e, loc);
  }
  if (op == Tok::Exclaim) {
    if (typeOf(e)->isVector())
      return compareWithZero(NodeKind::Equal, rvalue(e), loc);
    e = contextualBool(e);
    if (failed())
      return e;
    if (isIntConst(e))
      return constant(!node(e).int_value, types.get(TypeKind::Bool), loc);
    return add(NodeKind::LogicalNot, types.get(TypeKind::Bool), loc, e);
  }
  if (typeOf(e)->isEnum() && typeOf(e)->enumeration->is_scoped) {
    fail(loc, "invalid argument type '" + print(typeOf(e)) + "' to unary expression");
    return errorNode(loc);
  }
  if (op == Tok::Plus && rvalue(e) != NodeId::None && typeOf(rvalue(e))->isPointer())
    return rvalue(e);
  return unary(op, e, loc);
}

// ++ and --.
NodeId Parser::updateCXX(Tok op, NodeId e, SourceLoc loc, bool is_postfix) {
  if (failed())
    return e;
  NodeId args[] = {e};
  if (NodeId r = overloadedOperator(op, args, loc, is_postfix); r != NodeId::None)
    return r;
  if (failed())
    return e;
  e = args[0];
  if (!checkIncrement(e, op, loc))
    return errorNode(loc);
  if (typeOf(e)->isBool() || (typeOf(e)->isEnum())) {
    const std::string verb = op == Tok::PlusPlus ? "increment" : "decrement";
    fail(loc, typeOf(e)->isEnum()     ? "cannot " + verb + " expression of enum type '" + print(typeOf(e)) + "'"
              : op == Tok::MinusMinus ? "cannot decrement expression of type bool"
                                      : "ISO C++17 does not allow incrementing expression of type bool");
    return errorNode(loc);
  }
  NodeId r = compoundAssign(op == Tok::PlusPlus ? NodeKind::Add : NodeKind::Sub, e, constant(1, types.intType(), loc),
                            loc, is_postfix);
  if (!is_postfix && !failed() && node(r).is(NodeKind::Update))
    node(r).flags |= Node::LValue, node(r).type = typeOf(e);
  return r;
}

// Converts two pointers, or pointers to members, to one type. False if there is none.
bool Parser::compositePointer(NodeId &a, NodeId &b, SourceLoc loc) {
  const QualType ta = typeOf(a), tb = typeOf(b);
  if (ta->canonical == tb->canonical)
    return true;
  if (standardConversion(a, tb))
    return a = applyStandard(a, tb, loc), true;
  if (standardConversion(b, ta))
    return b = applyStandard(b, ta, loc), true;
  if (ta->isPointer() && tb->isPointer()) {
    const QualType pa = ta.element(), pb = tb.element();
    const unsigned quals = pa.quals() | pb.quals();
    QualType common;
    if (pa->isVoid() || pb->isVoid())
      common = types.voidType();
    else if (pa->canonical == pb->canonical || isBaseOf(pa, pb))
      common = pa;
    else if (isBaseOf(pb, pa))
      common = pb;
    else if (isSimilar(pa, pb)) {
      // Different qualifiers inside: const everywhere is enough to compare them.
      b = cast(b, ta);
      return true;
    }
    if (common) {
      const QualType type = types.pointerTo(types.qualified(common, quals));
      a = applyStandard(a, type, loc), b = applyStandard(b, type, loc);
      return !failed();
    }
  }
  if (ta->isMemberPointer() && tb->isMemberPointer() && isSameUnqualified(ta.element(), tb.element())) {
    const QualType x = ta->params[0], y = tb->params[0];
    if (x->canonical == y->canonical || isBaseOf(x, y) || isBaseOf(y, x)) {
      const QualType member = types.qualified(ta.element(), tb.element().quals());
      const QualType type = types.memberPointerTo(member, isBaseOf(x, y) ? y : x);
      a = applyStandard(a, type, loc), b = applyStandard(b, type, loc);
      return !failed();
    }
  }
  return false;
}

// An operator of the language on operands that are no classes.
NodeId Parser::builtinBinary(NodeKind op, NodeId a, NodeId b, SourceLoc loc) {
  if (op == NodeKind::LogicalAnd || op == NodeKind::LogicalOr)
    return logical(op, a, b, loc);
  a = rvalue(a);
  if (!failed())
    b = rvalue(b);
  if (failed())
    return errorNode(loc);
  const QualType ta = typeOf(a), tb = typeOf(b);
  const bool is_comparison = op >= NodeKind::Less && op <= NodeKind::NotEqual;
  const bool is_scoped = (ta->isEnum() && ta->enumeration->is_scoped) || (tb->isEnum() && tb->enumeration->is_scoped);
  auto invalid = [&] {
    if (!failed())
      fail(loc, "invalid operands to binary expression ('" + print(ta) + "' and '" + print(tb) + "')");
    return errorNode(loc);
  };
  if (is_scoped && (!is_comparison || ta->canonical != tb->canonical))
    return invalid();
  if (ta->isVoid() || tb->isVoid())
    return invalid();
  const bool pa = ta->isPointerLike() || ta->isMemberPointer(), pb = tb->isPointerLike() || tb->isMemberPointer();
  if (is_comparison && (pa || pb)) {
    const bool is_equality = op == NodeKind::Equal || op == NodeKind::NotEqual;
    const std::string both = "('" + print(ta) + "' and '" + print(tb) + "')";
    // 0 is a null pointer only for == and !=.
    if (!pa || !pb) {
      if ((pa ? tb : ta)->isInteger() && !isNullConstant(pa ? b : a) && !(pa ? ta : tb)->isMemberPointer()) {
        fail(loc, "comparison between pointer and integer " + both);
        return errorNode(loc);
      }
      if (!isNullConstant(pa ? b : a))
        return invalid();
      if (!is_equality && (pa ? ta : tb)->isPointer()) {
        fail(loc, "ordered comparison between pointer and zero " + both);
        return errorNode(loc);
      }
    }
    if (!is_equality && (ta->kind == TypeKind::NullPtr || tb->kind == TypeKind::NullPtr))
      return invalid();
    if (ta->kind == TypeKind::NullPtr && tb->kind == TypeKind::NullPtr) {
      const QualType bool_type = types.get(TypeKind::Bool);
      return add(NodeKind::Comma, bool_type, loc, toVoid(add(NodeKind::Comma, tb, loc, toVoid(a), b)),
                 constant(op == NodeKind::Equal, bool_type, loc));
    }
    if (!compositePointer(a, b, loc)) {
      if (!failed() && ta->isPointer() && tb->isPointer())
        fail(loc, "comparison of distinct pointer types " + both);
      return invalid();
    }
    if (!is_equality && !typeOf(a)->isPointer())
      return invalid();
    return add(op, types.get(TypeKind::Bool), loc, a, b);
  }
  if (op == NodeKind::Sub && ta->isPointer() && tb->isPointer() && !isSameUnqualified(ta.element(), tb.element())) {
    fail(loc, "'" + print(ta) + "' and '" + print(tb) + "' are not pointers to compatible types");
    return errorNode(loc);
  }
  return binary(op, a, b, loc);
}

// a.*b and a->*b.
NodeId Parser::memberAccess(NodeId a, NodeId b, bool is_arrow, SourceLoc loc) {
  b = rvalue(b);
  if (!failed() && typeOf(b)->isRecord()) {
    std::vector<QualType> to;
    operandTypes(b, false, to);
    for (QualType type : to)
      if (type->isMemberPointer())
        b = convertCopy(type, b, "converting to", loc);
  }
  if (is_arrow && !failed())
    a = dereference(rvalue(a), loc);
  if (failed())
    return errorNode(loc);
  const QualType type = typeOf(b);
  if (!type->isMemberPointer() || !typeOf(a)->isRecord()) {
    fail(loc, "invalid operands of a pointer to member ('" + print(typeOf(a)) + "' and '" + print(type) + "')");
    return errorNode(loc);
  }
  const bool is_lvalue = node(a).isLValue(), is_rvalue = !is_lvalue || node(a).isXValue();
  a = objectOf(a, loc);
  const Record &owner = *type->params[0]->record;
  if (typeOf(a)->record != &owner)
    a = toBase(a, owner, loc);
  if (failed())
    return errorNode(loc);
  const QualType member_type = type.element();
  if (member_type->isFunction()) {
    if (typeOf(a).quals() & ~member_type->method_quals & QualType::Mask & ~unsigned(QualType::Restrict)) {
      fail(loc, "the pointed-to function drops the qualifiers of the object");
      return errorNode(loc);
    }
    const unsigned ref = member_type->ref_qualifier;
    if ((ref == 2 && !is_rvalue) || (ref == 1 && is_rvalue && member_type->method_quals != QualType::Const)) {
      fail(loc, "the ref-qualifier of the pointed-to function does not fit the object");
      return errorNode(loc);
    }
    NodeId object = cast(addressOfObject(a, loc),
                         types.pointerTo(owner.type.with(member_type->method_quals & ~unsigned(QualType::Restrict))));
    return add(NodeKind::MemberAccess, member_type, loc, object, b);
  }
  const unsigned quals = typeOf(a).quals();
  NodeId r = add(NodeKind::MemberAccess, types.qualified(member_type, quals), loc, a, b);
  node(r).flags = Node::LValue | (is_lvalue ? node(a).flags & Node::XValue : unsigned(Node::XValue));
  return r;
}

NodeId Parser::binaryOperator(Tok op, NodeId a, NodeId b, SourceLoc loc) {
  if (failed())
    return errorNode(loc);
  if (op != Tok::DotStar && op != Tok::ArrowStar && !typeOf(a)->isRecord() && !typeOf(b)->isRecord()) {
    // cout << endl keeps the name as an argument.
    a = resolveName(a);
    if (!failed())
      b = resolveName(b);
    if (failed())
      return errorNode(loc);
  }
  if (op == Tok::DotStar)
    return memberAccess(a, b, false, loc);
  NodeId args[] = {a, b};
  if (NodeId r = overloadedOperator(op, args, loc); r != NodeId::None)
    return r;
  if (failed())
    return errorNode(loc);
  a = args[0], b = args[1];
  if (op == Tok::ArrowStar) {
    // The pointers that the operands convert to.
    std::vector<QualType> left, right;
    for (auto [e, out] : {std::pair(&a, &left), std::pair(&b, &right)})
      if (typeOf(*e)->isRecord())
        operandTypes(*e, false, *out);
    std::erase_if(left, [](QualType t) { return !t->isPointer(); });
    std::erase_if(right, [](QualType t) { return !t->isMemberPointer(); });
    if (left.size() == 1)
      a = convertCopy(left[0], a, "converting to", loc);
    if (right.size() == 1 && !failed())
      b = convertCopy(right[0], b, "converting to", loc);
    return failed() ? errorNode(loc) : memberAccess(a, b, true, loc);
  }
  if (op == Tok::Spaceship)
    return threeWay(a, b, loc);
  return builtinBinary(operatorInfo(op).kind, a, b, loc);
}

NodeId Parser::commaCXX(NodeId a, NodeId b, SourceLoc loc) {
  NodeId args[] = {a, b};
  if (NodeId r = overloadedOperator(Tok::Comma, args, loc); r != NodeId::None)
    return r;
  b = resolveName(b);
  if (failed())
    return b;
  const Node n = node(b);
  NodeId r = add(NodeKind::Comma, n.type, loc, toVoid(resolveName(a)), b);
  node(r).flags = n.flags & (Node::LValue | Node::XValue);
  return r;
}

NodeId Parser::subscriptCXX(NodeId a, std::vector<NodeId> &index, SourceLoc loc) {
  if (failed())
    return errorNode(loc);
  a = resolveName(a);
  if (typeOf(a)->isRecord() || (index.size() == 1 && typeOf(index[0])->isRecord())) {
    if (index.size() == 1) {
      NodeId args[] = {a, index[0]};
      if (NodeId r = overloadedOperator(Tok::LBracket, args, loc); r != NodeId::None)
        return r;
      a = args[0], index[0] = args[1];
    } else {
      std::vector<Decl *> found;
      if (Decl *d = lookupMember(*typeOf(a)->record, specialName("operator[]")))
        collectOverloads(d, found);
      Function *f = resolve(found, a, index, {}, false, "operator[]", loc);
      return f ? buildCall(*f, a, index, loc) : errorNode(loc);
    }
  }
  if (failed() || index.size() != 1) {
    fail(loc, "expected one subscript");
    return errorNode(loc);
  }
  // An element of a temporary array is one, too.
  NodeId &array = typeOf(a)->isArray() ? a : index[0];
  const bool is_array = typeOf(array)->isArray(),
             is_xvalue = is_array && (!node(array).isLValue() || node(array).isXValue());
  if (is_array)
    array = objectOf(array, loc);
  NodeId r = subscript(a, index[0], loc);
  if (is_xvalue && !failed())
    node(r).flags |= Node::XValue;
  return r;
}

//===----------------------------------------------------------------------===//
// Assignments and ?:
//===----------------------------------------------------------------------===//

NodeId Parser::assignCXX(NodeId a, NodeId b, SourceLoc loc) {
  if (failed())
    return errorNode(loc);
  a = resolveName(a);
  const QualType type = typeOf(a);
  if (type->isRecord()) {
    if (!requireComplete(type, loc))
      return errorNode(loc);
    std::vector<Decl *> found;
    if (Decl *d = lookupMember(*type->record, specialName("operator=")))
      collectOverloads(d, found);
    Function *f = resolve(found, a, {&b, 1}, {}, false, "operator=", loc);
    if (!f)
      return errorNode(loc);
    const NodeId r = buildCall(*f, a, {&b, 1}, loc, is_base_assignment);
    evaluateFromRight(r);
    return r;
  }
  b = failed() ? b : node(b).is(NodeKind::BracedList) ? initializeList(type.unqualified(), b, InitKind::Copy, loc) : b;
  NodeId args[] = {a, b};
  if (type->isEnum() && typeOf(b)->isRecord())
    b = convertCopy(type.unqualified(), b, "assigning to", loc), args[1] = b;
  if (failed())
    return errorNode(loc);
  if (node(a).is(NodeKind::BuiltinCall) && (node(a).flags & Node::Components))
    return assign(a, b, loc);
  if (!checkAssignable(a, loc))
    return errorNode(loc);
  b = convertCopy(type.unqualified(), b, "assigning to", loc);
  if (failed())
    return errorNode(loc);
  NodeId r = add(NodeKind::Assign, type, loc, a, b);
  node(r).flags |= Node::LValue;
  return r;
}

NodeId Parser::compoundAssignCXX(Tok op, NodeId a, NodeId b, SourceLoc loc) {
  if (failed())
    return errorNode(loc);
  if (!typeOf(a)->isRecord())
    b = resolveName(b);
  NodeId args[] = {a, b};
  if (!failed())
    if (NodeId r = overloadedOperator(op, args, loc); r != NodeId::None)
      return r;
  if (failed())
    return errorNode(loc);
  a = args[0], b = args[1];
  const QualType type = typeOf(a);
  if ((type->isEnum() || (typeOf(b)->isEnum() && typeOf(b)->enumeration->is_scoped)) && !failed()) {
    fail(loc, "invalid operands to compound assignment ('" + print(type) + "' and '" + print(typeOf(b)) + "')");
    return errorNode(loc);
  }
  NodeId r = compoundAssign(assignmentOperator(op), a, b, loc);
  if (!failed() && node(r).is(NodeKind::Update))
    node(r).flags |= Node::LValue, node(r).type = type;
  return r;
}

// a ?: b of C++, whose result can be an object: a variable has the address of the first operand.
NodeId Parser::conditionalOrObject(NodeId a, NodeId b, SourceLoc loc) {
  a = resolveName(a);
  if (!failed())
    b = resolveName(b);
  if (failed())
    return errorNode(loc);
  const bool are_objects = node(a).isLValue() && node(b).isLValue() && isSame(typeOf(a), typeOf(b));
  if (!function || isBitField(a) || !(are_objects || typeOf(a)->isRecord() || typeOf(b)->isRecord()))
    return conditionalOrValue(a, b, loc);
  const bool is_lvalue = node(a).isLValue() && !node(a).isXValue();
  if (!node(a).isLValue())
    a = materialize(a, loc);
  const NodeId address = addressOfObject(a, loc);
  Variable *v = createLocal(typeOf(address), specialName("{condition}"), loc);
  v->function = function;
  const NodeId store = add(NodeKind::Assign, v->type, loc, reference(v, loc), address);
  auto object = [&] {
    const NodeId o = dereference(rvalue(reference(v, loc)), loc);
    node(o).flags |= is_lvalue ? 0 : Node::XValue;
    return o;
  };
  const NodeId test = object(), r = conditionalCXX(test, object(), b, loc);
  if (failed())
    return errorNode(loc);
  const Node value = node(r);
  const NodeId both = add(NodeKind::Comma, value.type, loc, toVoid(store), r);
  node(both).flags = value.flags & (Node::LValue | Node::XValue);
  return both;
}

NodeId Parser::conditionalCXX(NodeId c, NodeId a, NodeId b, SourceLoc loc) {
  if (typeOf(c)->isVector())
    return vectorConditional(rvalue(c), a, b, loc);
  c = contextualBool(c);
  if (failed())
    return errorNode(loc);
  a = resolveName(a);
  if (!failed())
    b = resolveName(b);
  auto finish = [&](QualType type, unsigned flags) {
    if (failed())
      return errorNode(loc);
    if (isIntConst(c) && (!type->isRecord() || flags))
      // One that throws has no value of the type.
      if (const NodeId chosen = node(c).int_value ? a : b; type->isVoid() || !typeOf(chosen)->isVoid()) {
        node(chosen).flags |= Node::Paren;
        return chosen;
      }
    NodeId r = add(NodeKind::Conditional, type, loc, c, a, b);
    node(r).flags = flags;
    return r;
  };
  if (failed())
    return errorNode(loc);
  QualType ta = typeOf(a), tb = typeOf(b);
  auto is_throw = [&](NodeId e) { return node(e).is(NodeKind::Throw); };
  if (ta->isVoid() || tb->isVoid()) {
    if (is_throw(a) != is_throw(b) && !(ta->isVoid() && tb->isVoid())) {
      // The other one decides.
      NodeId &value = is_throw(a) ? b : a;
      if (typeOf(value)->isArray() || typeOf(value)->isFunction())
        value = rvalue(value);
      const Node v = node(value);
      return finish(v.type, v.flags & (Node::LValue | Node::XValue));
    }
    if (!ta->isVoid() || !tb->isVoid()) {
      fail(loc, "left operand to ? is '" + print(ta) + "', but right operand is '" + print(tb) + "'");
      return errorNode(loc);
    }
    return finish(types.voidType(), 0);
  }
  auto category = [&](NodeId e) { return node(e).flags & (Node::LValue | Node::XValue); };
  // Objects that only differ in qualifiers: the one with fewer becomes like the other.
  if (!isSame(ta, tb) && isSameUnqualified(ta, tb) && category(a) && category(a) == category(b)) {
    const bool is_b = isReferenceCompatible(ta, tb);
    NodeId &value = is_b ? b : a;
    if ((is_b || isReferenceCompatible(tb, ta)) && !isBitField(value)) {
      const QualType to = is_b ? ta : tb;
      value = referTo(bindReference(types.referenceTo(to, node(value).isXValue()), value, loc), loc), ta = tb = to;
      if (!failed())
        return finish(to, category(is_b ? a : b));
    }
  }
  // One side may become the other one, by a conversion that a class has or by qualifiers.
  if (!isSame(ta, tb) && (ta->isRecord() || tb->isRecord())) {
    auto converts = [&](NodeId from, NodeId to) -> QualType {
      const Node x = node(from), y = node(to);
      if (y.isLValue()) {
        const QualType reference = types.referenceTo(y.type, y.isXValue());
        const Conversion k = conversionTo(from, reference);
        // It has to bind directly.
        if (k && !k.is_ambiguous &&
            (isReferenceRelated(y.type, x.type) ? x.isLValue()
                                                : k.function && k.function->function_kind == FunctionKind::Conversion &&
                                                      k.function->type.element()->isReference()))
          return reference;
      }
      const QualType value = y.type->isArray() || y.type->isFunction() ? typeOf(rvalue(to)) : y.type.unqualified();
      if (x.type->isRecord() && y.type->isRecord() &&
          (x.type->record == y.type->record || isBaseOf(y.type, x.type) || isBaseOf(x.type, y.type))) {
        if ((x.type->record == y.type->record || isBaseOf(y.type, x.type)) && !(x.type.quals() & ~y.type.quals()))
          return y.type;
        return {};
      }
      const Conversion k = conversionTo(from, value);
      return k && !k.is_ambiguous ? value : QualType();
    };
    const QualType ab = converts(a, b), ba = converts(b, a);
    if (failed())
      return errorNode(loc);
    if (ab && ba && !(isSameUnqualified(ta, tb))) {
      fail(loc, "conditional expression is ambiguous; '" + print(ta) + "' can be converted to '" + print(tb) +
                    "' and vice versa");
      return errorNode(loc);
    }
    if (ab || ba) {
      NodeId &value = ab ? a : b;
      const QualType to = ab ? ab : ba;
      value = to->isReference() ? referTo(bindReference(to, value, loc), loc)
                                : convertCopy(to, value, "converting to", loc);
      if (failed())
        return errorNode(loc);
      if (to->kind == TypeKind::RValueReference)
        node(value).flags |= Node::XValue;
      if (to->isRecord())
        node(value).type = typeOf(value).with(to.quals());
      ta = typeOf(a), tb = typeOf(b);
    }
  }
  if (isSame(ta, tb) && category(a) == category(b) && category(a))
    return finish(ta, category(a));
  // Bit-fields and arrays of one type.
  if (ta->isRecord() || tb->isRecord()) {
    if (!isSameUnqualified(ta, tb)) {
      // A builtin conversion of both.
      std::vector<QualType> xa, xb;
      operandTypes(a, false, xa), operandTypes(b, false, xb);
      if (xa.size() == 1 && xb.size() == 1 && xa[0]->isScalar() && xb[0]->isScalar()) {
        a = convertCopy(xa[0], a, "converting to", loc), b = convertCopy(xb[0], b, "converting to", loc);
        return failed() ? errorNode(loc) : conditionalCXX(c, a, b, loc);
      }
      fail(loc, "incompatible operand types ('" + print(ta) + "' and '" + print(tb) + "')");
      return errorNode(loc);
    }
    const QualType type = ta.with(tb.quals());
    a = convertCopy(type, a, "converting to", loc);
    if (!failed())
      b = convertCopy(type, b, "converting to", loc);
    return finish(type, 0);
  }
  a = rvalue(a), b = rvalue(b);
  if (failed())
    return errorNode(loc);
  ta = typeOf(a), tb = typeOf(b);
  if (isSame(ta, tb))
    return finish(ta, 0);
  if (ta->isArithmetic() && tb->isArithmetic() && !(ta->isEnum() && ta->enumeration->is_scoped) &&
      !(tb->isEnum() && tb->enumeration->is_scoped)) {
    const QualType type = usualArithmetic(a, b);
    return finish(type, 0);
  }
  const bool pa = ta->isPointerLike() || ta->isMemberPointer(), pb = tb->isPointerLike() || tb->isMemberPointer();
  if ((pa || pb) && (pa || isNullConstant(a)) && (pb || isNullConstant(b)) && compositePointer(a, b, loc))
    return finish(typeOf(a), 0);
  if (!failed())
    fail(loc, "incompatible operand types ('" + print(ta) + "' and '" + print(tb) + "')");
  return errorNode(loc);
}

//===----------------------------------------------------------------------===//
// Casts
//===----------------------------------------------------------------------===//

// Undoes a standard conversion. Returns None if static_cast cannot do it.
NodeId Parser::staticCastBack(NodeId e, QualType type, SourceLoc loc) {
  const NodeId value = rvalue(e);
  const QualType from = typeOf(value);
  if (failed())
    return value;
  if (type->isVector() && from->isReal())
    return splat(value, type, loc);
  if (type->isPointer() && from->isPointer()) {
    const QualType a = from.element(), b = type.element();
    if (a.quals() & ~b.quals() & ~unsigned(QualType::Restrict))
      return NodeId::None;
    if (a->isVoid() && !b->isFunction())
      return cast(value, type, false);
    if (a->isRecord() && b->isRecord() && isBaseOf(a, b))
      return checkBaseAccess(*b->record, *a->record, loc) ? pointerToDerived(value, type, loc) : errorNode(loc);
    if (a->canonical == b->canonical || isSimilar(a, b))
      return cast(value, type, false);
    return NodeId::None;
  }
  if (type->isMemberPointer() && from->isMemberPointer() && isBaseOf(type->params[0], from->params[0]))
    return adjustMemberPointer(value, type, loc);
  if (type->isEnum() && (from->isInteger() || from->isFloat()))
    return cast(value, type, false);
  if (from->isEnum() && (type->isInteger() || type->isFloat()))
    return cast(value, type, false);
  return NodeId::None;
}

// Another class in a pointer to a member: one that is derived, or the base again.
NodeId Parser::adjustMemberPointer(NodeId e, QualType type, SourceLoc loc) {
  const QualType from = typeOf(e);
  const bool is_derived = isBaseOf(from->params[0], type->params[0]);
  const Record &base = *(is_derived ? from : type)->params[0]->record,
               &derived = *(is_derived ? type : from)->params[0]->record;
  if (!checkBaseAccess(derived, base, loc))
    return errorNode(loc);
  NodeId object = opaque(types.pointerTo(derived.type), loc);
  object = toBase(dereference(object, loc), base, loc);
  if (failed())
    return errorNode(loc);
  int64_t offset = 0;
  for (NodeId n = object; node(n).is(NodeKind::ToBase); n = node(n).a) {
    const BaseClass &b = typeOf(node(n).a)->record->bases[uint32_t(node(n).b)];
    if (b.is_virtual) {
      fail(loc, "conversion from pointer to member of class '" + print(from->params[0]) +
                    "' via virtual base is not allowed");
      return errorNode(loc);
    }
    offset += b.offset;
  }
  if (!is_derived)
    offset = -offset;
  type = type.unqualified();
  if (node(e).is(NodeKind::MemberConstant)) {
    const Node n = node(e);
    NodeId r = add(NodeKind::MemberConstant, type, loc, NodeId::None, NodeId(uint32_t(n.b) + uint32_t(offset)));
    node(r).decl = n.decl;
    return r;
  }
  return add(NodeKind::AdjustMemberPointer, type, loc, e, constant(offset, types.get(TypeKind::Long), loc));
}

NodeId Parser::staticCast(NodeId e, QualType type, SourceLoc loc, bool with_other) {
  auto invalid = [&] {
    if (with_other && !failed())
      return NodeId::None;
    if (!failed())
      fail(loc, "static_cast from '" + print(typeOf(e)) + "' to '" + print(type) + "' is not allowed");
    return errorNode(loc);
  };
  if (failed())
    return errorNode(loc);
  if (type->isVoid())
    return toVoid(resolveName(e));
  if (type->isReference()) {
    const QualType target = type.element();
    const QualType from = typeOf(e);
    if (node(e).isLValue() || typeOf(e)->isFunction()) {
      if (type->kind == TypeKind::RValueReference && !target->isFunction() && isReferenceCompatible(target, from)) {
        NodeId object = toXValue(e, loc);
        if (isBitField(object))
          object = materialize(convertCopy(types.unqualified(target), object, "casting", loc), loc);
        if (target->isRecord() && from->record != target->record)
          object = toBase(object, *target->record, loc);
        if (failed())
          return errorNode(loc);
        if (!isSame(typeOf(object), target))
          node(object).type = target;
        return object;
      }
      if (from->isRecord() && target->isRecord() && isBaseOf(from, target) && !(from.quals() & ~target.quals()) &&
          (type->kind == TypeKind::RValueReference || !node(e).isXValue())) {
        completeRecord(*target->record);
        if (!checkBaseAccess(*target->record, *from->record, loc))
          return errorNode(loc);
        NodeId object = toDerived(e, *target->record, loc);
        if (failed())
          return errorNode(loc);
        node(object).type = target;
        return type->isLValueReference() ? object : toXValue(object, loc);
      }
    }
    if (!conversionTo(e, type)) {
      // T &(x) may use explicit conversions.
      if (failed())
        return errorNode(loc);
      if (typeOf(e)->isRecord()) {
        if (const Conversion c = userConversion(e, type, true); c && c.function && !c.is_ambiguous) {
          const NodeId r = referTo(cast(addressOfObject(buildCall(*c.function, e, {}, loc), loc), type), loc);
          if (type->kind == TypeKind::RValueReference && !target->isFunction())
            node(r).flags |= Node::XValue;
          return r;
        }
      }
      // A list in parentheses makes no temporary.
      if (type->isLValueReference() || !target->isRecord() || isSame(from.unqualified(), target.unqualified()) ||
          (target->record->is_aggregate && !node(e).is(NodeKind::BracedList)))
        return invalid();
      return staticCast(initializeDirect(types.unqualified(target), {&e, 1}, loc), type, loc, with_other);
    }
    NodeId r = bindReference(type, e, loc);
    if (failed())
      return errorNode(loc);
    r = referTo(r, loc);
    if (type->kind == TypeKind::RValueReference && !target->isFunction())
      node(r).flags |= Node::XValue;
    return r;
  }
  if (type->isRecord() || typeOf(e)->isRecord() || node(e).is(NodeKind::BracedList)) {
    if (with_other && !type->isRecord() && !userConversion(e, type, true))
      return invalid();
    return initializeDirect(type.unqualified(), {&e, 1}, loc);
  }
  if (type->isArray() && options.lang.standard >= LangOptions::CXX20)
    return initializeDirect(type, {&e, 1}, loc);
  if (type->isArray() || type->isFunction())
    return invalid();
  if (conversionTo(e, type)) {
    NodeId r = convertCopy(type, e, "casting", loc);
    if (!failed() && node(r).is(NodeKind::Load))
      return add(NodeKind::Cast, type.unqualified(), loc, r);
    return r;
  }
  if (failed())
    return errorNode(loc);
  if (node(e).is(NodeKind::OverloadSet)) {
    Function *f = type->isMemberPointer() ? functionOfType(e, type, /*is_any_class=*/true) : nullptr;
    if (!f)
      return invalid();
    e = addressOfFunction(*f, node(e).extra, loc);
  }
  const NodeId r = staticCastBack(e, type, loc);
  return r == NodeId::None ? invalid() : r;
}

NodeId Parser::constCast(NodeId e, QualType type, SourceLoc loc, bool is_c_style) {
  e = resolveName(e);
  if (failed())
    return errorNode(loc);
  if (type->isReference() && node(e).isLValue() && isSimilar(type.element(), typeOf(e)) &&
      (type->kind == TypeKind::RValueReference || !node(e).isXValue())) {
    NodeId r = referTo(cast(addressOfObject(e, loc), type), loc);
    if (type->kind == TypeKind::RValueReference)
      node(r).flags |= Node::XValue;
    return r;
  }
  if (type->kind == TypeKind::RValueReference && isSimilar(type.element(), typeOf(e)))
    return materialize(e, loc);
  if (!is_c_style && !type->isReference() && !(type->isPointer() && !type.element()->isFunction()) &&
      !type->isMemberPointer()) {
    fail(loc, type->isPointer() ? "const_cast to '" + print(type) + "', which is a pointer to function"
                                : "const_cast to '" + print(type) +
                                      "', which is not a reference, pointer-to-object, or pointer-to-data-member");
    return errorNode(loc);
  }
  if (!type->isReference() && isSimilar(type, typeOf(rvalue(e))) && !type->isRecord())
    return cast(rvalue(e), type, false);
  return NodeId::None;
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

void Parser::failSmaller(QualType type, SourceLoc loc) {
  fail(loc, "cast from pointer to smaller type '" + print(type) + "' loses information");
}

NodeId Parser::reinterpretCast(NodeId e, QualType type, SourceLoc loc) {
  if (node(e).is(NodeKind::OverloadSet) && (type->isPointer() || type->isMemberPointer()))
    if (Function *f = functionOfType(e, type, /*is_any_class=*/true))
      e = addressOfFunction(*f, node(e).extra, loc);
  e = resolveName(e);
  if (failed())
    return errorNode(loc);
  if (type->isReference()) {
    if (!node(e).isLValue() && !typeOf(e)->isFunction())
      return NodeId::None;
    NodeId address = typeOf(e)->isFunction() ? rvalue(e) : addressOfObject(e, loc);
    NodeId r = referTo(cast(address, type, false), loc);
    if (type->kind == TypeKind::RValueReference && !type.element()->isFunction())
      node(r).flags |= Node::XValue;
    return r;
  }
  e = rvalue(e);
  if (failed())
    return errorNode(loc);
  const QualType from = typeOf(e);
  const bool is_integer = type->isInteger() || type->isEnum();
  if (is_integer && from->isPointer() && sizeOf(type) < 8) {
    failSmaller(type, loc);
    return errorNode(loc);
  }
  if ((type->isPointer() && (from->isPointer() || from->isInteger())) ||
      (is_integer && from->isPointerLike() && sizeOf(type) >= 8) ||
      (from->canonical == type->canonical && type->isScalar()))
    return cast(e, type, false);
  if (type->isMemberPointer() && from->isMemberPointer() &&
      type.element()->isFunction() == from.element()->isFunction())
    return add(NodeKind::Cast, type.unqualified(), loc, e);
  if (type->isVector() || from->isVector())
    return sizeOf(type) == sizeOf(from) ? cast(e, type, false) : NodeId::None;
  return NodeId::None;
}

// The value of a class is const if the type that an expression names is.
NodeId Parser::qualifyValue(NodeId value, QualType type) {
  if (type.quals() && type->isRecord() && !failed() && value != NodeId::None && !node(value).isLValue())
    node(value).type = type;
  return value;
}

// (type)e and type(e).
NodeId Parser::castCXX(NodeId e, QualType type, SourceLoc loc) {
  if (failed())
    return errorNode(loc);
  if (type->isVoid())
    return toVoid(resolveName(e));
  const Node n = node(e);
  if (!n.is(NodeKind::OverloadSet) && !n.is(NodeKind::BracedList) && !type->isReference() && !type->isRecord() &&
      !n.type->isRecord()) {
    // Scalars: what C does, except for the classes that pointers refer to.
    NodeId value = rvalue(e);
    if (failed())
      return value;
    const QualType from = typeOf(value);
    const bool is_related = type->isPointer() && from->isPointer() && type.element()->isRecord() &&
                            from.element()->isRecord() &&
                            (isBaseOf(type.element(), from.element()) || isBaseOf(from.element(), type.element()));
    if (is_related)
      return isBaseOf(type.element(), from.element()) ? pointerToBase(value, type, loc)
                                                      : pointerToDerived(value, type, loc);
    if (from->isPointer() && (type->isInteger() || type->isEnum()) && !type->isBool() && sizeOf(type) < 8) {
      failSmaller(type, loc);
      return errorNode(loc);
    }
    if (!type->isMemberPointer() && !from->isMemberPointer())
      return explicitCast(value, type, loc);
  }
  if (!n.is(NodeKind::OverloadSet)) {
    if (type->isReference() || type->isPointer() || type->isMemberPointer()) {
      if (NodeId r = constCast(e, type, loc); r != NodeId::None || failed())
        return r;
      // The qualifiers do not matter for the others.
      if (type->isReference() && node(e).isLValue() && typeOf(e).quals() & ~type.element().quals()) {
        const Node o = node(e);
        NodeId object = body->nodes.push(o);
        node(object).type = o.type.unqualified();
        e = object;
      }
    }
  }
  // Not for the arguments of a constructor.
  const bool outer = std::exchange(ignores_base_access, !type->isRecord());
  const NodeId r = staticCast(e, type, loc, true);
  ignores_base_access = outer;
  if (r != NodeId::None || failed())
    return qualifyValue(r, type);
  if (NodeId r = reinterpretCast(e, type, loc); r != NodeId::None || failed())
    return r;
  fail(loc, "cannot cast from type '" + print(typeOf(e)) + "' to type '" + print(type) + "'");
  return errorNode(loc);
}

NodeId Parser::dynamicCast(NodeId e, QualType type, SourceLoc loc) {
  const bool is_reference = type->isReference();
  const QualType target = type->isReference() || type->isPointer() ? type.element() : QualType();
  auto invalid = [&](const std::string &message) {
    if (!failed())
      fail(loc, message);
    return errorNode(loc);
  };
  e = resolveName(e);
  if (!is_reference && !failed())
    e = rvalue(e);
  if (failed())
    return errorNode(loc);
  if (!target || (!target->isRecord() && !(target->isVoid() && !is_reference)))
    return invalid("invalid target type '" + print(type) + "' for dynamic_cast");
  if (target->isRecord() && !requireComplete(target, loc))
    return errorNode(loc);
  if (is_reference)
    e = objectOf(e, loc);
  const QualType from = is_reference ? typeOf(e) : typeOf(e)->isPointer() ? typeOf(e).element() : QualType();
  if (!from || !from->isRecord() || !requireComplete(from, loc))
    return invalid("cannot use dynamic_cast to convert from '" + print(typeOf(e)) + "' to '" + print(type) + "'");
  if (from.quals() & ~target.quals())
    return invalid("dynamic_cast from '" + print(typeOf(e)) + "' to '" + print(type) + "' casts away qualifiers");
  // To the class itself or a base it is no run-time operation.
  if (target->isRecord() && (from->record == target->record || isBaseOf(target, from))) {
    if (is_reference)
      return staticCast(e, type, loc, false);
    return convertCopy(type, e, "casting", loc);
  }
  if (!options.rtti && !target->isVoid())
    return invalid("use of dynamic_cast requires -frtti");
  if (!from->record->is_polymorphic)
    return invalid("'" + print(from) + "' is not polymorphic");
  NodeId pointer = is_reference ? addressOfObject(e, loc) : e;
  NodeId r = add(NodeKind::DynamicCast, types.pointerTo(target), loc, pointer);
  node(r).extra = is_reference;
  if (!is_reference)
    return r;
  r = dereference(r, loc);
  if (type->kind == TypeKind::RValueReference)
    node(r).flags |= Node::XValue;
  return r;
}

// static_cast<T>(e) and its relatives.
NodeId Parser::parseNamedCast() {
  const Tok kind = t->kind;
  const SourceLoc loc = t->loc;
  next();
  expect(Tok::Less);
  const bool outer_end = std::exchange(is_greater_end, true);
  const QualType type = parseTypeName();
  is_greater_end = outer_end;
  expectGreater();
  expect(Tok::LParen);
  const bool outer_paren_end = std::exchange(is_greater_end, false);
  NodeId e = kind == Tok::StaticCast && at(Tok::LBrace) ? parseInitializerClause() : parseExpression();
  is_greater_end = outer_paren_end;
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  if (kind == Tok::StaticCast)
    return qualifyValue(staticCast(e, type, loc, false), type);
  if (kind == Tok::DynamicCast)
    return dynamicCast(e, type, loc);
  if (kind == Tok::ReinterpretCast && !node(e).is(NodeKind::OverloadSet)) {
    const QualType from = typeOf(e)->isArray() ? types.pointerTo(typeOf(e).element()) : typeOf(e);
    const bool is_reference = type->isReference() && node(e).isLValue() && !typeOf(e)->isFunction();
    if (is_reference ? castsAwayQualifiers(types.pointerTo(type.element()), types.pointerTo(typeOf(e)))
                     : castsAwayQualifiers(type, from)) {
      fail(loc, "reinterpret_cast from '" + print(from) + "' to '" + print(type) + "' casts away qualifiers");
      return errorNode(loc);
    }
  }
  const NodeId r = kind == Tok::ConstCast ? constCast(e, type, loc, false) : reinterpretCast(e, type, loc);
  if (r != NodeId::None || failed())
    return r;
  fail(loc, std::string(spelling(kind)) + " from '" + print(typeOf(e)) + "' to '" + print(type) + "' is not allowed");
  return errorNode(loc);
}

// T(args) or T{args}, behind the type.
// `is_empty`: with ().
bool Parser::checkConstructed(QualType type, bool is_empty, SourceLoc loc) {
  if (type->isFunction())
    fail(loc, "cannot create object of function type '" + print(type) + "'");
  else if (type->isArray() && is_empty)
    fail(loc, "array types cannot be value-initialized");
  return !failed();
}

NodeId Parser::parseConstruction(QualType type, SourceLoc loc) {
  const NodeId value = construction(type, loc);
  // Of one that is evaluated the temporary uses it.
  if (is_unevaluated && !failed() && !type->isReference() && elementOf(type)->isRecord())
    useDestructor(*elementOf(type)->record, loc);
  return failed() ? errorNode(loc) : value;
}

NodeId Parser::construction(QualType &type, SourceLoc loc) {
  if (at(Tok::LBrace)) {
    NodeId list = parseBracedList();
    if (failed())
      return list;
    if (containsAuto(type) || type->kind == TypeKind::TemplateId)
      deduceInitialized(type, {&list, 1}, true, InitKind::Direct, loc);
    if (failed())
      return errorNode(loc);
    if (type->isVoid())
      return toVoid(constant(0, types.intType(), loc));
    if (!checkConstructed(type, false, loc))
      return errorNode(loc);
    const Decl *outer = std::exchange(initialized_variable, nullptr);
    NodeId value = initialize(type, list, InitKind::Direct, loc);
    initialized_variable = outer;
    if (failed())
      return errorNode(loc);
    if (type->isReference())
      return referTo(value, loc);
    return qualifyValue(value, type);
  }
  expect(Tok::LParen);
  std::vector<NodeId> args;
  parseArguments(args);
  if (failed())
    return errorNode(loc);
  if (containsAuto(type) || type->kind == TypeKind::TemplateId)
    deduceInitialized(type, args, false, InitKind::Direct, loc);
  if (failed())
    return errorNode(loc);
  if (args.size() == 1 && !node(args[0]).is(NodeKind::BracedList))
    return castCXX(args[0], type, loc);
  if (type->isVoid() && args.empty())
    return toVoid(constant(0, types.intType(), loc));
  if (!checkConstructed(type, args.empty(), loc))
    return errorNode(loc);
  const Decl *outer = std::exchange(initialized_variable, nullptr);
  NodeId value = initializeDirect(type, args, loc);
  initialized_variable = outer;
  return failed() ? errorNode(loc) : type->isReference() ? referTo(value, loc) : qualifyValue(value, type);
}

//===----------------------------------------------------------------------===//
// new and delete
//===----------------------------------------------------------------------===//

// `op`: New or Delete.
void Parser::declareAllocation(Tok op, bool is_array, std::span<const QualType> params) {
  const bool is_new = op == Tok::New;
  QualType type = types.function(is_new ? types.pointerTo(types.voidType()) : types.voidType(), params, true, false);
  if (!is_new)
    type = types.method(type, 0, 0, true);
  const std::string name = std::string(is_new ? "operator new" : "operator delete") + (is_array ? "[]" : "");
  Function *f = create<Function>(DeclKind::Function, 0, specialName(name), type);
  f->function_kind = FunctionKind::Operator;
  f->op = op;
  f->is_array_operator = is_array;
  f->linkage = Linkage::External;
  f->num_required = params.size();
  f->is_implicit = true;
  std::vector<Variable *> variables;
  for (QualType p : params)
    variables.push_back(createLocal(p, nullptr, 0));
  f->params = arena.copy(std::span<Variable *const>(variables));
  declare(f, global_names);
  f->order = 0;
}

// operator new and delete that nobody has to declare.
void Parser::declareOperatorsNew() {
  const QualType pointer = types.pointerTo(types.voidType()), size = types.sizeType();
  const QualType one[] = {size}, freed[] = {pointer}, sized[] = {pointer, size};
  for (bool is_array : {false, true}) {
    declareAllocation(Tok::New, is_array, one);
    declareAllocation(Tok::Delete, is_array, freed);
    if (options.lang.standard >= LangOptions::CXX14)
      declareAllocation(Tok::Delete, is_array, sized);
  }
}

// std::align_val_t. Those with it exist without <new>, too, but few programs need them.
QualType Parser::alignmentType() {
  Decl *d = find(global_names, specialName("std"));
  if (d && targetOf(d)->kind != DeclKind::Namespace)
    return {};
  auto *ns = static_cast<NamespaceDecl *>(d ? targetOf(d) : nullptr);
  if (!ns) {
    ns = create<NamespaceDecl>(DeclKind::Namespace, 0, specialName("std"), {});
    ns->members.parent = &global_names;
    ns->members.owner = ns;
    declare(ns, global_names);
  }
  Identifier *name = specialName("align_val_t");
  if (Decl *known = typeAmong(lookupInScopeOf(ns->members, name)))
    return known->type;
  Enum *e = create<Enum>(DeclKind::Enum, 0, name, {});
  e->type = types.enumeration(e);
  e->members.kind = DeclScope::Enum;
  e->members.owner = e;
  e->members.parent = e->scope = &ns->members;
  e->underlying = types.sizeType();
  e->is_scoped = e->is_complete = e->is_fixed = true;
  declare(e, ns->members);
  const QualType pointer = types.pointerTo(types.voidType()), size = types.sizeType();
  const QualType one[] = {size, e->type}, freed[] = {pointer, e->type}, sized[] = {pointer, size, e->type};
  for (bool is_array : {false, true}) {
    declareAllocation(Tok::New, is_array, one);
    declareAllocation(Tok::Delete, is_array, freed);
    declareAllocation(Tok::Delete, is_array, sized);
  }
  return e->type;
}

static bool isAlignmentType(QualType t) {
  return t->isEnum() && t->enumeration->is_scoped && t->enumeration->name &&
         t->enumeration->name->name == "align_val_t";
}

// The function that frees an object: of the class, or a global one. Sets the flags of what it gets.
Function *Parser::findDelete(QualType type, bool is_array, bool is_global, unsigned &flags, SourceLoc loc,
                             bool may_destroy) {
  const Identifier *name = specialName(is_array ? "operator delete[]" : "operator delete");
  while (type->isArray())
    type = type.element();
  std::vector<Decl *> found;
  bool is_member = false;
  if (!is_global && type->isRecord() && completeRecord(*type->record))
    if (Decl *d = lookupMember(*type->record, name))
      collectOverloads(d, found), is_member = true;
  const bool is_aligned = !type->isVoid() && tryComplete(type) && alignOf(type) > 16;
  if (is_aligned && options.lang.standard >= LangOptions::CXX17)
    alignmentType();
  if (found.empty())
    collectOverloads(find(global_names, name), found);
  const bool wants_size = is_member
                              ? false
                              : tryComplete(type) && !type->isVoid() && options.lang.standard >= LangOptions::CXX14 &&
                                    options.sized_deallocation && (!is_array || cookieSize(type));
  Function *best = nullptr;
  int best_score = -1;
  bool is_optional = false;
  for (Decl *d : found) {
    if (d->kind != DeclKind::Function)
      continue;
    auto &f = static_cast<Function &>(*d);
    const std::span<const QualType> p = f.type->params;
    if (p.empty() || !p[0]->isPointer())
      continue;
    unsigned own = is_array ? unsigned(DeleteArray) : 0;
    size_t i = 1;
    if (i != p.size() && p[i]->isRecord() && p[i]->record->name && p[i]->record->name->name == "destroying_delete_t")
      own |= DeleteDestroying, ++i;
    if (i != p.size() && p[i]->canonical == types.sizeType()->canonical)
      own |= DeleteSized, ++i;
    if (i != p.size() && isAlignmentType(p[i]))
      own |= DeleteAligned, ++i;
    // A new-expression has nothing to free with it.
    is_optional |= own & DeleteDestroying && !may_destroy;
    if (i != p.size() || ((own & DeleteDestroying) && !may_destroy))
      continue;
    const int score = (bool(own & DeleteDestroying) << 2) + ((bool(own & DeleteAligned) == is_aligned) << 1) +
                      (bool(own & DeleteSized) == wants_size);
    if (score > best_score)
      best = &f, best_score = score, flags = own;
  }
  if (!best && is_optional)
    return nullptr;
  if (!best)
    fail(loc, "no suitable 'operator delete' for '" + print(type) + "'");
  else
    noteUse(*best, loc);
  return failed() ? nullptr : best;
}

// Bytes in front of an array that hold how many objects there are to destroy.
uint32_t Parser::cookieSize(QualType type) {
  while (type->isArray())
    type = type.element();
  if (!type->isRecord() || !tryComplete(type))
    return 0;
  const Record &r = *type->record;
  bool needs_size = !r.has_trivial_destructor;
  if (!needs_size)
    for (Decl *d = lookupMember(*type->record, specialName("operator delete[]")); d; d = d->next)
      if (Decl *f = targetOf(d); f->kind == DeclKind::Function)
        needs_size |= f->type->params.size() == 2 && f->type->params[1]->canonical == types.sizeType()->canonical;
  // The ABI of Arm has the size of an element in it, too.
  return needs_size ? std::max(options.target.isMacOS() ? 16u : 8u, alignOf(type)) : 0;
}

// The type after new, with the first bound of an array in `count`.
QualType Parser::parseNewType(NodeId &count) {
  DeclSpec spec;
  // Braces behind it are the initializer.
  spec.place = "";
  parseSpecifiers(spec, /*is_type_only=*/true);
  Declarator d;
  d.loc = t->loc;
  QualType type = failed() ? spec.type : parsePointers(spec.type, d);
  if (at(Tok::LBracket) && !failed()) {
    next();
    count = at(Tok::RBracket) ? constant(~0ull, types.sizeType(), t->loc) : parseExpression();
    expect(Tok::RBracket);
    if (at(Tok::LBracket))
      type = parseArrayBounds(type);
  }
  return type;
}

NodeId Parser::parseNew(bool is_global) {
  const SourceLoc loc = t->loc;
  next();
  const bool outer_end = std::exchange(is_greater_end, false);
  std::vector<NodeId> placement;
  QualType type;
  NodeId count = NodeId::None;
  // "new (T(x)) U" has an argument there.
  const Token *after = at(Tok::LParen) ? afterBracket(t) : t;
  const bool is_type_in_parens = at(Tok::LParen) && isTypeName(peek()) && !after->is(Tok::Identifier) &&
                                 !after->is(Tok::ColonColon) && !isTypeStart(*after);
  if (at(Tok::LParen) && !is_type_in_parens) {
    next();
    parseArguments(placement);
  }
  if (at(Tok::LParen) && !failed()) {
    next();
    type = parseTypeName();
    expect(Tok::RParen);
  } else if (!failed()) {
    type = parseNewType(count);
  }
  is_greater_end = outer_end;
  if (failed())
    return errorNode(loc);
  if (count == NodeId::None && type->isArray()) {
    count = type->is_variable ? rvalue(reference(type->size_variable, loc))
                              : constant(type->is_unbounded ? ~0ull : type->count, types.sizeType(), loc);
    type = type.element();
  }
  if (isVariable(type)) {
    fail(loc, "array size is not a constant expression");
    return errorNode(loc);
  }
  if (count != NodeId::None && !checkElement(type, loc))
    return errorNode(loc);
  if (type->isReference()) {
    fail(loc, "cannot allocate reference type '" + print(type) + "' with new");
    return errorNode(loc);
  }
  const bool is_array = count != NodeId::None;
  const bool is_deduced_count = is_array && isIntConst(count) && uint64_t(node(count).int_value) == ~0ull;

  // The value.
  NewInfo info{};
  info.init = info.filler = info.count = NodeId::None;
  const bool has_init = at(Tok::LParen) || at(Tok::LBrace);
  const Decl *outer_variable = std::exchange(initialized_variable, nullptr);
  if (!is_array) {
    QualType object = type;
    if (containsAuto(type) && !has_init)
      fail(loc, "new expression for type '" + print(type) + "' requires a constructor argument");
    if (!failed() && has_init && at(Tok::LParen) && peek().is(Tok::RParen) && !containsAuto(type) &&
        type->kind != TypeKind::TemplateId) {
      next(), next();
      info.init = initializeValue(object, loc);
    } else if (!failed()) {
      info.init = parseInitializerOf(object, loc, false);
    }
    type = object;
  } else if (!failed()) {
    if (!requireComplete(type, loc, "allocation of incomplete type"))
      return errorNode(loc);
    if (at(Tok::LBrace)) {
      NodeId list = parseBracedList();
      const std::vector<NodeId> items = failed() ? std::vector<NodeId>() : listOf(list);
      QualType array = types.unboundedArrayOf(type);
      if (items.size() == 1 && isStringForArray(array, items[0]))
        info.num_inits = 1;
      if (!failed() && !items.empty()) {
        info.init = initializeArray(array, list, loc);
        if (!failed())
          info.num_inits = array->count;
      }
      if (is_deduced_count && !failed())
        count = constant(info.num_inits, types.sizeType(), loc);
      if (!failed() && !(isIntConst(count) && node(count).int_value <= info.num_inits))
        info.filler = initializeEmpty(type, loc);
      if (!failed() && isIntConst(count) && node(count).int_value < info.num_inits)
        fail(loc, "excess elements in array initializer");
    } else if (at(Tok::LParen)) {
      next();
      if (accept(Tok::RParen)) {
        info.filler = initializeValue(type, loc);
      } else {
        std::vector<NodeId> args;
        parseArguments(args);
        QualType array = types.unboundedArrayOf(type);
        if (options.lang.standard < LangOptions::CXX20 && !(args.size() == 1 && typeOf(args[0])->isArray()))
          fail(loc, "array 'new' cannot have initialization arguments");
        if (!failed()) {
          info.init = initializeArray(array, bracedList(args, loc), loc, /*checks_narrowing=*/false);
          info.num_inits = failed() ? 0 : array->count;
          if (is_deduced_count)
            count = constant(info.num_inits, types.sizeType(), loc);
          info.filler = initializeEmpty(type, loc);
        }
      }
    } else {
      info.filler = initializeDefault(type, loc);
      if (!failed() && isTopConst(type) && !hasDefaultValue(type))
        fail(loc, "default initialization of an object of const type '" + print(type) + "'");
    }
  }
  initialized_variable = outer_variable;
  if (failed())
    return errorNode(loc);
  if (type->isReference() || type->isFunction() || !requireComplete(type, loc, "allocation of incomplete type") ||
      !checkConcrete(type, loc)) {
    fail(loc, "cannot allocate an object of type '" + print(type) + "'");
    return errorNode(loc);
  }
  info.type = type;
  if (is_array) {
    const QualType from = typeOf(count);
    if (from->isRecord())
      count = contextualInteger(count);
    count = failed() ? count : rvalue(count);
    // C++14: it is converted.
    if (!failed() && typeOf(count)->isFloat() && options.lang.standard >= LangOptions::CXX14)
      count = cast(count, types.sizeType());
    if (failed() || !typeOf(count)->isInteger()) {
      if (failed())
        return errorNode(loc);
      fail(loc, "array size expression has non-integer type '" + print(typeOf(count)) + "'");
      return errorNode(loc);
    }
    if (isIntConst(count) && isSigned(typeOf(count)) && __int128(node(count).int_value) < 0) {
      fail(loc, "array size is negative");
      return errorNode(loc);
    }
    info.count = cast(promote(count), types.sizeType());
    // A negative number becomes a huge one, which fails.
    info.cookie = cookieSize(type);
  }

  // The function that allocates.
  const Identifier *name = specialName(is_array ? "operator new[]" : "operator new");
  QualType object = type;
  while (object->isArray())
    object = object.element();
  const bool is_aligned = alignOf(type) > 16 && options.lang.standard >= LangOptions::CXX17;
  const QualType alignment = is_aligned ? alignmentType() : QualType();
  std::vector<Decl *> found;
  bool is_member = false;
  if (!is_global && object->isRecord())
    if (Decl *d = lookupMember(*object->record, name))
      collectOverloads(d, found), is_member = true;
  if (!is_member)
    collectOverloads(find(global_names, name), found);
  std::vector<NodeId> args{opaque(types.sizeType(), loc)};
  std::vector<Candidate> candidates;
  if (alignment) {
    std::vector<NodeId> with_align = args;
    with_align.push_back(opaque(alignment, loc));
    with_align.insert(with_align.end(), placement.begin(), placement.end());
    addCandidates(found, NodeId::None, with_align, {}, false, candidates);
    info.has_align = !candidates.empty();
    if (info.has_align)
      args = with_align;
  }
  if (!info.has_align)
    args.insert(args.end(), placement.begin(), placement.end());
  if (failed())
    return errorNode(loc);
  Function *allocate = resolve(found, NodeId::None, args, {}, false, name->name, loc);
  if (!allocate || !noteUse(*allocate, loc))
    return errorNode(loc);
  std::vector<NodeId> converted;
  convertArguments(*allocate, args, converted, loc);
  if (failed())
    return errorNode(loc);
  info.allocate = allocate;
  const size_t num_fixed = 1 + info.has_align;
  info.placement = arena.copy(std::span<const NodeId>(converted).subspan(num_fixed));
  info.may_return_null = isNoexcept(*allocate);
  // Placement new of the library returns its argument, and nothing has to be remembered.
  if (!is_member && placement.size() == 1 && allocate->type->params.size() == 2 &&
      allocate->type->params[1]->isPointer()) {
    info.cookie = 0;
    info.may_return_null = false;
  }
  if (failed())
    return errorNode(loc);

  // The one that frees if the constructor throws.
  const bool may_throw = info.init != NodeId::None || info.filler != NodeId::None;
  if ((may_throw || is_member) && placement.empty()) {
    // A class says whether it can be freed, although nothing may throw.
    unsigned flags = 0;
    Function *const f = findDelete(type, is_array, is_global, flags, loc, /*may_destroy=*/false);
    if (may_throw)
      info.free = f;
    info.frees_with_size = flags & DeleteSized;
    info.frees_with_align = flags & DeleteAligned;
  } else if (may_throw || is_member) {
    const Identifier *delete_name = specialName(is_array ? "operator delete[]" : "operator delete");
    std::vector<Decl *> deletes;
    if (is_member)
      collectOverloads(lookupMember(*object->record, delete_name), deletes);
    else
      collectOverloads(find(global_names, delete_name), deletes);
    for (Decl *d : deletes)
      if (d->kind == DeclKind::Function && d->type->params.size() == allocate->type->params.size() &&
          std::equal(d->type->params.begin() + 1, d->type->params.end(), allocate->type->params.begin() + 1,
                     [](QualType x, QualType y) { return x->canonical == y->canonical; }))
        info.free = static_cast<Function *>(d);
  }
  // delete(p, size) frees what new without arguments allocates, unless the class also has delete(p).
  if (const Function *f = info.free; f && !placement.empty() && f->type->params.size() == 2 && !f->type->is_variadic &&
                                     isSame(f->type->params[1], types.sizeType()) &&
                                     options.lang.standard >= LangOptions::CXX11) {
    bool has_plain = !f->parent && (options.lang.standard < LangOptions::CXX14 || !options.sized_deallocation);
    for (const Decl *d = f->parent ? find(f->parent->members, f->name) : nullptr; d; d = d->next)
      has_plain |= d->kind == DeclKind::Function && d->type->params.size() == 1;
    if (!has_plain)
      fail(loc, "'new' expression with placement arguments refers to non-placement 'operator delete'");
  }
  if (info.free && !placement.empty() && !failed())
    noteUse(const_cast<Function &>(*info.free), loc);
  if (!may_throw)
    info.free = nullptr;
  if (is_array && object->isRecord())
    useDestructor(*object->record, loc);
  if (failed())
    return errorNode(loc);
  const uint32_t number = body->news.push(info);
  return add(NodeKind::New, types.pointerTo(type), loc, NodeId(number));
}

NodeId Parser::parseDelete(bool is_global) {
  const SourceLoc loc = t->loc;
  next();
  const bool is_array = at(Tok::LBracket) && peek().is(Tok::RBracket);
  if (is_array)
    next(), next();
  NodeId e = resolveName(parseCast());
  if (failed())
    return e;
  if (typeOf(e)->isRecord()) {
    // The only conversion to a pointer.
    std::vector<QualType> to;
    operandTypes(e, false, to);
    std::erase_if(to, [](QualType x) { return !x->isPointer(); });
    if (to.size() == 1)
      e = convertCopy(to[0], e, "converting to", loc);
  }
  e = failed() ? e : rvalue(e);
  if (failed() || !typeOf(e)->isPointer() || typeOf(e).element()->isFunction()) {
    fail(loc, "cannot delete expression of type '" + print(typeOf(e)) + "'");
    return errorNode(loc);
  }
  const QualType type = typeOf(e).element();
  QualType object = type;
  while (object->isArray())
    object = object.element();
  if (object->isRecord())
    completeRecord(*object->record);
  unsigned flags = 0;
  Function *f = failed() ? nullptr : findDelete(type, is_array, is_global, flags, loc);
  // A destroying operator delete calls the destructor itself.
  if (const Function *d = object->isRecord() ? object->record->destructor : nullptr;
      d && !failed() && (!(flags & DeleteDestroying) || d->is_virtual) && checkAccess(*d, loc) && d->is_deleted)
    fail(loc, "attempt to use a deleted function");
  if (failed())
    return errorNode(loc);
  if (!f)
    return errorNode(loc);
  NodeId r = add(NodeKind::Delete, types.voidType(), loc, e);
  node(r).b = NodeId(is_array ? cookieSize(type) : 0);
  node(r).decl = f;
  node(r).extra = flags | (is_array ? DeleteArray : 0) | (is_global ? unsigned(DeleteGlobal) : 0);
  return r;
}

// The value of a class that converts to one integer type.
NodeId Parser::contextualInteger(NodeId e) {
  if (!typeOf(e)->isRecord())
    return rvalue(e);
  std::vector<QualType> to;
  operandTypes(e, false, to);
  std::erase_if(to, [](QualType x) { return !x->isInteger(); });
  if (to.size() == 1)
    return convertCopy(to[0], e, "converting to", locOf(e));
  fail(locOf(e), "value of type '" + print(typeOf(e)) + "' does not convert to one integer type");
  return errorNode(locOf(e));
}

//===----------------------------------------------------------------------===//
// Exceptions and types at run time
//===----------------------------------------------------------------------===//

NodeId Parser::parseThrow() {
  const SourceLoc loc = t->loc;
  next();
  if (at(Tok::Semi) || at(Tok::RParen) || at(Tok::Colon) || at(Tok::Comma) || at(Tok::RBrace) || at(Tok::RBracket))
    return add(NodeKind::Throw, types.voidType(), loc);
  NodeId e = resolveName(parseAssignment());
  if (failed())
    return e;
  QualType type = typeOf(e);
  if (type->isArray() || type->isFunction())
    e = rvalue(e), type = typeOf(e);
  type = type.unqualified();
  QualType object = type;
  const bool is_pointer = type->isPointer() && !type.element()->isVoid() && !type.element()->isFunction();
  if (is_pointer)
    object = type.element();
  if (type->isVoid() ||
      !requireComplete(object, loc,
                       is_pointer ? "cannot throw pointer to object of incomplete type"
                                  : "cannot throw object of incomplete type") ||
      !checkConcrete(type, loc)) {
    if (!failed())
      fail(loc, "cannot throw object of incomplete type '" + print(type) + "'");
    return errorNode(loc);
  }
  // A variable that does not outlive the exception is moved.
  if (const Variable *v = movableVariable(e);
      v && (v->is_parameter ? !try_scope && !is_function_tried : v->local_scope >= try_scope))
    e = moveIfPossible(type, e, loc);
  e = convertCopy(type, e, "throwing", loc);
  if (!failed() && type->isRecord())
    useDestructor(*type->record, loc, "exception object of type");
  return failed() ? e : add(NodeKind::Throw, types.voidType(), loc, e);
}

// The local variable of the function that a name stands for, if it can be moved from when the function ends.
const Variable *Parser::movableVariable(NodeId e) {
  const Node n = node(e);
  if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Variable) {
    const auto *v = static_cast<const Variable *>(n.decl);
    if ((v->is_local || v->is_parameter) && v->function == function && !v->type.isVolatile())
      return v;
  }
  if (n.is(NodeKind::Deref) && node(n.a).is(NodeKind::Load) && typeOf(n.a)->kind == TypeKind::RValueReference &&
      node(node(n.a).a).is(NodeKind::DeclRef)) {
    const auto *v = static_cast<const Variable *>(node(node(n.a).a).decl);
    if ((v->is_local || v->is_parameter) && v->function == function && !n.type.isVolatile())
      return v;
  }
  return nullptr;
}

// `e` as an rvalue if that initializes an object of the type.
NodeId Parser::moveIfPossible(QualType type, NodeId e, SourceLoc loc) {
  if (!type->isRecord() && !typeOf(e)->isRecord() && !type->isReference())
    return e;
  NodeId moved = toXValue(e, loc);
  return conversionTo(moved, type) ? moved : e;
}

QualType Parser::typeInfoType(SourceLoc loc) {
  Decl *d = find(global_names, specialName("std"));
  while (d && targetOf(d)->kind != DeclKind::Namespace)
    d = d->next;
  d = d ? typeAmong(lookupInScopeOf(static_cast<NamespaceDecl *>(targetOf(d))->members, specialName("type_info")))
        : nullptr;
  if (!d) {
    fail(loc, "you need to include <typeinfo> before using the 'typeid' operator");
    return types.intType();
  }
  return d->type.with(QualType::Const);
}

NodeId Parser::parseTypeid() {
  const SourceLoc loc = t->loc;
  next();
  const bool is_type = at(Tok::LParen) && isCastAt(true);
  expect(Tok::LParen);
  if (!options.rtti)
    fail(loc, "use of typeid requires -frtti");
  const QualType info = failed() ? QualType() : typeInfoType(loc);
  if (failed())
    return errorNode(loc);
  QualType type;
  NodeId object = NodeId::None;
  if (is_type) {
    type = parseTypeName();
  } else {
    // Only an object of a polymorphic class is evaluated.
    const unsigned outer_temporaries = num_temporaries;
    const uint32_t first_node = body->nodes.size();
    SourceLoc member{};
    SourceLoc *const outer_member = std::exchange(member_without_object, &member);
    NodeId e = resolveName(parseExpression());
    member_without_object = outer_member;
    if (failed())
      return errorNode(loc);
    type = typeOf(e);
    if (node(e).isLValue() && type->isRecord() && completeRecord(*type->record) && type->record->is_polymorphic) {
      object = e;
      if (member != SourceLoc{} && !is_unevaluated && !complain(member, "invalid use of non-static data member"))
        return errorNode(loc);
    } else
      num_temporaries = outer_temporaries, markUnevaluated(first_node);
  }
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  if (type->isReference())
    type = type.element();
  type = types.unqualified(type);
  if (type->isRecord() && !requireComplete(type, loc))
    return errorNode(loc);
  NodeId r = add(NodeKind::TypeInfoOf, info, loc, object, opaque(type, loc));
  node(r).flags = Node::LValue;
  return r;
}

// The nodes from `start` on are in an operand that is not evaluated.
void Parser::markUnevaluated(uint32_t start) {
  for (uint32_t i = start; i < body->nodes.size(); ++i)
    node(NodeId(i)).flags |= Node::Unevaluated;
}

// Classes that calls return in an operand that is not evaluated, from the node `start` on, could be destroyed.
// `top`: the operand of decltype, for which that does not matter.
void Parser::checkTemporaries(uint32_t start, NodeId top) {
  while (top != NodeId::None && node(top).is(NodeKind::Comma))
    top = node(top).b;
  for (uint32_t i = start; i < body->nodes.size() && !failed(); ++i)
    if (const Node n = node(NodeId(i)); n.is(NodeKind::Call) && n.type->isRecord() && NodeId(i) != top)
      useDestructor(*n.type->record, n.loc);
}

// Whether one of the nodes from `start` on can throw.
bool Parser::throwsSince(uint32_t start) {
  bool throws = false;
  for (uint32_t i = start; i != body->nodes.size() && !failed() && !throws; ++i) {
    const Node n = node(NodeId(i));
    throws = canThrow(*body, n);
    // So do the destructors of temporaries.
    if (n.is(NodeKind::CompoundLiteral) && !(n.flags & Node::Unevaluated) && n.type->isRecord() &&
        n.type->record->destructor)
      throws |= !isNoexcept(*n.type->record->destructor);
  }
  return throws;
}

// The destructor of the value does not throw.
bool Parser::isDestroyedQuietly(NodeId e) {
  return failed() || node(e).isLValue() || !typeOf(e)->isRecord() || !typeOf(e)->record->destructor ||
         isNoexcept(*typeOf(e)->record->destructor);
}

NodeId Parser::parseNoexcept() {
  const SourceLoc loc = t->loc;
  const BracketGuard bracket_guard(*this);
  next();
  expect(Tok::LParen);
  const uint32_t start = body->nodes.size();
  bool throws = false;
  {
    const UnevaluatedGuard guard(*this);
    NodeId e = resolveName(parseExpression());
    throws = throwsSince(start) || !isDestroyedQuietly(e);
    checkTemporaries(start);
  }
  expect(Tok::RParen);
  return constant(!throws, types.get(TypeKind::Bool), loc);
}
