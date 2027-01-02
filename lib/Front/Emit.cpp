//===- Emit.cpp - What the client gets, and when --------------------------===//
#include "Front/Unit.h"
#include "HIR/Operands.h"
#include "Support/TreeMap.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Functions
//===----------------------------------------------------------------------===//

// Whether the function is only another name for a function of the library that it calls: inlined, it would not end.
static bool callsItself(const Function &f, const Body &b) {
  // Empty for a mangled name.
  auto symbol = [](const Function &g) -> std::string_view {
    return !g.attrs.rare->asm_name.empty() ? g.attrs.rare->asm_name
           : g.is_extern_c                 ? std::string_view(g.name->name)
                                           : "";
  };
  const std::string_view name = symbol(f);
  if (name.empty())
    return false;
  return std::ranges::any_of(b.nodes, [&](const Node &n) {
    if (n.is(NodeKind::BuiltinCall)) {
      const std::string_view callee = builtinInfo(n.extra).name;
      return callee.starts_with("__builtin_") && callee.substr(10) == name;
    }
    // A function that calls itself by its own name is an ordinary recursive one.
    return n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Function && n.decl != &f &&
           symbol(as<Function>(*n.decl)) == name;
  });
}

bool Emission::isEmittedAtOnce(const Function &f) const {
  return isRoot(f) || (f.linkage == Linkage::External && !f.is_available_externally);
}

bool Emission::isInlineOnly(const Function &f) const {
  const bool is_gnu = u.options.gnu89_inline || f.attrs.gnu_inline;
  return f.linkage == Linkage::External && f.is_inline && !(is_gnu ? f.is_gnu_external : f.is_extern_inline);
}

// Gives the function to the client, with its body.
// "extern template" can wait, and say of a class that another file has its members.
void Declarations::readInstantiation(Entity &e, const DeclTree *tree) {
  u.readDefinitions(tree);
  u.templates.noteOtherFile(e);
}

void Emission::freeBody(Function &f) {
  // Constant expressions need the others.
  if (!f.is_constexpr && !f.keeps_body)
    delete std::exchange(f.body, nullptr);
}

void Declarations::emit(Fn &f) {
  if (u.loud.has_failed || f.is_emitted)
    return;
  readInstantiation(f, f.tree);
  // What is defaulted in the class is no part of an instantiation.
  if ((f.instance && f.instance->is_extern && !(f.is_defaulted && !f.is_defaulted_later)) ||
      (f.attrs.gnu_inline && f.is_inline && f.linkage == Linkage::External)) {
    // Another file has it, but an inline one may be inlined here.
    if (!f.is_inline || !(u.options.inline_definitions || f.attrs.always_inline))
      return;
    f.is_available_externally = true;
  }
  if (!needBody(f) || u.hasErrors())
    return;
  f.is_emitted = true;
  if (!f.is_available_externally || !callsItself(f, *f.body))
    u.client.define(f, *f.body);
  u.emission.freeBody(f);
}

//===----------------------------------------------------------------------===//
// Variables
//===----------------------------------------------------------------------===//

uint32_t Emission::nextLocalNumber(const Function *f, const Identifier *name) { return u.local_numbers[{f, name}]++; }

bool Emission::needsInitializer(const Variable &v) {
  return v.has_dynamic_init ||
         (u.init.needsDestructor(v.type) && !v.attrs.no_destroy && !v.has_constant_destruction);
}

void Emission::noteDestruction(Variable &v) {
  v.has_constant_destruction = u.since(LangOptions::CXX20) && !v.has_dynamic_init && u.init.needsDestructor(v.type) &&
                               u.constants.hasConstantDestruction(v);
}

bool Emission::hasDefinition(const Var &v) {
  if (v.instance && v.instance->from) {
    if (v.instance->is_extern)
      return false;
    u.readDefinitions(v.tree);
    const VariableTree *t = v.tree;
    while (t && !Templates::defines(*t, v))
      t = t->next_declaration();
    return t;
  }
  if (!v.tree || (v.instance && v.instance->is_extern))
    return v.is_inline;
  u.readDefinitions(v.tree);
  const VariableTree *const other = v.tree->definition;
  if (v.tree->style != InitStyle::None && !v.is_static_member)
    return true;
  if (v.is_static_member) {
    if (v.is_inline || (other && other != v.tree))
      return true;
    // "template <> int F<char>::n;" only declares.
    return v.tree->qualified() && v.tree->style != InitStyle::None;
  }
  const VariableTree &tree = other ? *other : *v.tree;
  return tree.style != InitStyle::None || !tree.specifiers || tree.specifiers->storage != Storage::Extern;
}

void Emission::defineStatic(const Cx &cx, Variable &v, SourceLoc loc, SmallVector<NodeId> *out) {
  v.is_defined = true;
  if (const VariableTree *tree = as<Var>(v).tree) {
    tree = tree->definition ? tree->definition : tree;
    v.definition = tree->base + tree->extent.last + 1;
  }
  const bool is_local = v.linkage == Linkage::None;
  // How functions reach it depends on that.
  if (v.tls != TLSKind::None || (is_local && out)) {
    v.has_dynamic_init = u.constants.needsDynamicInitialization(v);
    noteDestruction(v);
  }
  if (!is_local) {
    u.unit.definitions.push_back(&v);
  } else if (out) {
    const bool is_guarded = needsInitializer(v);
    out->push_back(u.nodes.add(cx, is_guarded ? NodeKind::GuardedInit : NodeKind::Declare, u.types.voidType(), loc,
                               is_guarded && v.has_dynamic_init ? v.init : NodeId::None));
    cx.node(out->back()).decl = &v;
  }
}

void Declarations::emit(Var &v) {
  if (u.loud.has_failed || v.is_defined || v.linkage == Linkage::None)
    return;
  readInstantiation(v, v.tree);
  if (!u.emission.hasDefinition(v) || !initialize(v) || u.hasErrors())
    return;
  u.emission.defineStatic({}, v, v.loc, nullptr);
}

void Emission::setThread(Variable &v, const Specifiers &spec) {
  if (!spec.is_thread)
    return;
  v.tls = TLSKind::GeneralDynamic;
  if (!spec.may_run_code)
    return;
  Fn *f = u.create<Fn>(DeclKind::Function, v.loc, v.name,
                       u.types.function(u.types.pointerTo(u.types.voidType()), {}, true, false));
  f->typed = State::Known;
  // Those of other compilers for references return something else.
  f->linkage = v.type->isReference() ? Linkage::Internal : v.linkage;
  if (u.options.target.isMacOS()) {
    f->is_linkonce = v.is_linkonce;
  } else {
    f->is_linkonce = f->linkage == Linkage::External;
    f->attrs.visibility = f->is_linkonce ? 3 : 0; // hidden
  }
  f->is_defined = f->is_emitted = f->is_inline = true;
  v.ownRare(u.arena).thread_wrapper = f;
}

bool Emission::checkThread(const Cx &cx, Variable &v, const Specifiers &spec) {
  return !spec.is_thread || spec.may_run_code || !u.constants.needsDynamicInitialization(v) ||
         cx.failTo(v.loc, "initializer for thread-local variable must be a constant expression");
}

//===----------------------------------------------------------------------===//
// Functions that initialize variables
//===----------------------------------------------------------------------===//

static bool isOfTemplate(const Variable &v) {
  if (v.instance)
    return !v.instance->is_explicit_specialization;
  return v.scope && v.scope->kind == DeclScope::Class && Classes::isInTemplate(*as<Record>(v.scope->owner));
}

// Those that an expression names.
static void variablesOfTemplates(const Body &b, NodeId id, std::vector<Var *> &list) {
  const Node &n = b[id];
  if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Variable)
    if (auto &v = const_cast<Var &>(as<Var>(*n.decl)); isOfTemplate(v))
      list.push_back(&v);
  forEachOperand(b, n, [&](NodeId operand) { variablesOfTemplates(b, operand, list); });
}

void Emission::noteName(Var &v) {
  if (!isOfTemplate(v))
    return;
  if (is_checking_unused)
    named_by_unused.push_back(&v);
  if (!v.is_named && !v.is_used)
    v.is_named = true, named_variables.push_back(&v);
}

void Emission::noteConstantExpression(const Body &b, NodeId e) { variablesOfTemplates(b, e, named_variables); }

void Emission::findDynamicInitializers(size_t &num_done) {
  for (; num_done != u.unit.definitions.size() && !u.loud.has_failed; ++num_done)
    if (Entity *e = u.unit.definitions[num_done]; e->kind == DeclKind::Variable) {
      Variable &v = as<Variable>(*e);
      v.has_dynamic_init = u.constants.needsDynamicInitialization(v);
      noteDestruction(v);
      if (v.init == NodeId::None)
        continue;
      if (!v.has_dynamic_init) {
        if (v.is_constexpr)
          noteConstantExpression(*v.body, v.init);
        continue;
      }
      // They are defined now: the lowering of the initializer uses them too late for the order.
      std::vector<Var *> named;
      variablesOfTemplates(*v.body, v.init, named);
      for (Var *w : named)
        if (u.decls.initialize(*w) && !w->is_defined &&
            (!w->type.isConst() || u.constants.needsDynamicInitialization(*w)))
          w->is_used = true, u.client.first_uses.push_back(w);
    }
  for (; num_initialized_names != named_variables.size() && !u.loud.has_failed; ++num_initialized_names) {
    Var &v = *named_variables[num_initialized_names];
    if (!v.is_used && !v.is_defined && hasDefinition(v) && u.decls.initialize(v) &&
        (u.constants.needsDynamicInitialization(v) || needsInitializer(v)))
      v.is_used = true, u.client.first_uses.push_back(&v);
  }
}

static Fn *createInitializer(Unit &u, const std::string &name) {
  Fn *f = u.create<Fn>(DeclKind::Function, 0, &u.identifiers.get(name),
                       u.types.function(u.types.voidType(), {}, true, false));
  f->typed = State::Known;
  f->linkage = Linkage::Internal;
  f->is_extern_c = f->is_defined = f->is_used = f->is_emitted = true;
  f->attrs.ownRare(u.arena).asm_name = f->name->name;
  return f;
}

// A function that runs before main.
void Emission::defineInitializer(const Cx &cx, const SmallVector<NodeId> &statements, uint32_t priority) {
  std::string name;
  if (priority != 65535) {
    const std::string digits = std::to_string(priority);
    name = "_GLOBAL__I_" + std::string(6 - digits.size(), '0') + digits;
  } else {
    std::string file = u.unit.name.substr(u.unit.name.rfind('/') + 1);
    for (char &c : file)
      if (!isalnum(c) && c != '_' && c != '.')
        c = '_';
    name = "_GLOBAL__sub_I_" + file + (u.num_init_functions ? "." + std::to_string(u.num_init_functions) : "");
  }
  ++u.num_init_functions;
  Fn *f = createInitializer(u, name);
  f->attrs.is_constructor = true;
  f->attrs.ownRare(u.arena).constructor_priority = priority;
  f->is_initializer = true;
  cx.body().root = u.classes.block(cx, statements, 0, 0);
  u.client.define(*f, cx.body());
}

// What a thread does before it uses the variables that need code for their value.
void Emission::defineThreadInitializer(const Cx &cx, const SmallVector<NodeId> &variables, bool has_guard) {
  const std::string suffix = u.num_thread_initializers ? "." + std::to_string(u.num_thread_initializers) : "";
  ++u.num_thread_initializers;
  SmallVector<NodeId> statements;
  if (has_guard) {
    // static __thread char guard; if (guard) return; guard = 1;
    const QualType flag = u.types.charType();
    Var *guard = u.create<Var>(DeclKind::Variable, 0, &u.identifiers.get("__tls_guard" + suffix), flag);
    guard->typed = guard->initialized = State::Known;
    guard->attrs.ownRare(u.arena).asm_name = guard->name->name;
    guard->linkage = Linkage::Internal;
    guard->tls = TLSKind::GeneralDynamic;
    guard->is_defined = guard->is_used = true;
    guard->body = &cx.body();
    u.unit.definitions.push_back(guard);
    const NodeId is_done = u.init.contextualBool(cx, u.nodes.reference(cx, guard, 0));
    const NodeId stop = u.classes.statement(cx, NodeKind::Return, 0);
    statements.push_back(u.classes.statement(cx, NodeKind::If, 0, is_done, stop));
    const NodeId object = u.nodes.reference(cx, guard, 0);
    statements.push_back(u.nodes.toVoid(cx, u.operators.assignCXX(cx, object, u.nodes.constant(cx, 1, flag, 0), 0)));
  }
  statements.insert(statements.end(), variables.begin(), variables.end());
  Fn *f = createInitializer(u, "__tls_init" + suffix);
  cx.body().root = u.classes.block(cx, statements, 0, 0);
  u.client.define(*f, cx.body());
}

// The functions that run before main, one for each priority. Returns whether there were new variables.
bool Emission::emitInitializers() {
  TreeMap<uint32_t, SmallVector<NodeId>> statements;
  // Variables of templates have no order with others, but those may use them.
  SmallVector<NodeId> unordered, inline_variables, of_threads, of_templates;
  Body &globals = u.unit.globals;
  if (globals.scopes.empty())
    globals.scopes.push({0, 0});
  BodyState state{globals};
  state.is_shared = true;
  Cx cx;
  cx.state = &state;
  cx.errors = &u.loud;
  // An initializer is needed for what it does even if nothing uses the variable, except in templates.
  for (Entity *e : u.unit.definitions) {
    if (e->kind != DeclKind::Variable)
      continue;
    auto &v = as<Variable>(*e);
    const bool is_in_template = isOfTemplate(v);
    if (v.is_init_emitted || (is_in_template && !v.is_used) || !needsInitializer(v))
      continue;
    v.is_init_emitted = true;
    // What is known already only needs its destructor at the end.
    const NodeId n =
        u.nodes.add(cx, NodeKind::GuardedInit, u.types.voidType(), v.loc, v.has_dynamic_init ? v.init : NodeId::None);
    cx.node(n).decl = &v;
    (is_in_template           ? v.tls == TLSKind::None ? unordered : of_templates
     : v.is_inline            ? inline_variables
     : v.tls != TLSKind::None ? of_threads
                              : statements[v.attrs.rare->init_priority])
        .push_back(n);
  }
  // They were found by their first use, but run in the order of the source.
  auto variable_of = [&](NodeId n) -> const Variable & { return as<Variable>(*cx.node(n).decl); };
  auto comes_before = [&](NodeId a, NodeId b) {
    const Variable &v = variable_of(a), &w = variable_of(b);
    return (v.definition ? v.definition : v.order) < (w.definition ? w.definition : w.order);
  };
  std::ranges::stable_sort(inline_variables, comes_before);
  for (NodeId n : inline_variables) {
    const Variable &v = variable_of(n);
    SmallVector<NodeId> &list = v.tls != TLSKind::None ? of_threads : statements[v.attrs.rare->init_priority];
    list.insert(std::ranges::find_if(list, [&](NodeId x) { return comes_before(n, x); }), n);
  }
  for (const auto &[priority, nodes] : statements)
    defineInitializer(cx, nodes, priority);
  if (!unordered.empty()) {
    // Clang and g++ initialize these in the order in which the source names them, which programs rely on, and first
    // what the initializer of another one names.
    std::unordered_map<const Decl *, NodeId> waiting;
    for (NodeId n : unordered)
      waiting.emplace(cx.node(n).decl, n);
    SmallVector<NodeId> sorted;
    auto visit = [&](auto &self, const Decl *d) -> void {
      const auto it = waiting.find(d);
      if (it == waiting.end())
        return;
      const NodeId n = it->second;
      waiting.erase(it);
      std::vector<Var *> named;
      variablesOfTemplates(globals, n, named);
      for (const Variable *v : named)
        self(self, v);
      sorted.push_back(n);
    };
    for (const Var *v : named_variables)
      visit(visit, v);
    // Those that no expression names, as with an explicit instantiation.
    for (NodeId n : unordered)
      visit(visit, cx.node(n).decl);
    defineInitializer(cx, sorted, 65535);
  }
  if (!of_threads.empty())
    defineThreadInitializer(cx, of_threads);
  // A thread initializes each of these when it uses it; it has a guard of its own.
  for (NodeId n : of_templates)
    defineThreadInitializer(cx, {n}, false);
  return !statements.empty() || !unordered.empty() || !of_threads.empty() || !of_templates.empty();
}

//===----------------------------------------------------------------------===//
// The end of the file
//===----------------------------------------------------------------------===//

void Unit::useCDefinition(const Fn &f) {
  // Reads those that wait.
  global.find(f.name);
  const auto [first, last] = c_definitions.equal_range(f.name);
  Cx cx;
  cx.errors = &loud;
  for (auto it = first; it != last; ++it)
    if (Decl *d = lookup.entityOf(cx, *it->second); d && d != &f && d->kind == DeclKind::Function)
      if (auto &g = as<Fn>(*d); g.is_extern_c && !std::exchange(g.is_used, true))
        client.first_uses.push_back(&g);
}

void Unit::redefineName(Entity &e) {
  if (e.linkage != Linkage::External || (options.lang.isCXX() && !e.is_extern_c) || !e.attrs.rare->asm_name.empty())
    return;
  const auto it = std::ranges::find(new_names, e.name, &NewName::name);
  if (it != new_names.end())
    e.attrs.ownRare(arena).asm_name = it->asm_name;
}

void Unit::finishC() {
  for (Identifier *name : weak_names) {
    const Symbol *s = global.find(name);
    const auto it = s ? unseen.end() : unseen.find(name);
    Decl *d = s ? s->entity : it != unseen.end() ? it->second : nullptr;
    if (d && (d->kind == DeclKind::Variable || d->kind == DeclKind::Function))
      as<Entity>(d)->attrs.weak = true;
  }
  // Tentative definitions of arrays without a size have one element.
  for (Entity *e : unit.definitions)
    if (e->kind == DeclKind::Variable && !nodes.tryComplete(e->type)) {
      if (e->type->isArray() && e->type->is_unbounded && isComplete(e->type.element()))
        e->type = types.arrayOf(e->type.element(), 1);
      else if (e->attrs.rare->alias.empty())
        return loud.report(e->loc, "tentative definition has type '" + print(e->type) + "' that is never completed");
    }
  // A later declaration may have made one external.
  for (Fn *f : deferred)
    f->is_available_externally = emission.isInlineOnly(*f);
  // An alias names its target in a string, so nothing else reads it.
  for (size_t i = 0; i != unit.definitions.size(); ++i)
    if (const std::string_view target = unit.definitions[i]->attrs.rare->alias; !target.empty())
      global.find(&identifiers.get(target));
  // The order of `unit.definitions` and `deferred` is that of the symbols in the object file.
  auto sort = [&](auto &list) {
    auto comes_first = [&](const Entity *a, const Entity *b) {
      return definition_orders.lookup(a) < definition_orders.lookup(b);
    };
    if (!is_reordered || std::ranges::is_sorted(list, comes_first))
      return false;
    std::ranges::stable_sort(list, comes_first);
    return true;
  };
  // A gnu_inline definition of a header waits also if its name is declared, until something uses that.
  auto read_used = [&] {
    bool has_read = false;
    for (Identifier *&name : inline_only_names)
      if (const Symbol *s = name ? global.findKnown(name) : nullptr;
          s && s->entity && s->entity->kind == DeclKind::Function && as<Entity>(s->entity)->is_used) {
        global.find(name);
        name = nullptr, has_read = true;
      }
    return has_read;
  };
  // A definition may use others that come before or after it.
  for (bool has_changed = true; has_changed && !hasErrors() && !loud.has_failed;) {
    sort(unit.definitions);
    has_changed = client.defineVariables(unit);
    has_changed |= read_used();
    sort(deferred);
    for (size_t i = 0; i != deferred.size(); ++i) {
      Fn *const f = deferred[i];
      // No other file has to have the definition of a weak one.
      if (f->attrs.weak && (f->is_used || emission.isEmittedAtOnce(*f)))
        f->is_available_externally = false;
      if (f->is_emitted || !(f->is_used || emission.isEmittedAtOnce(*f)) ||
          (f->is_available_externally && !options.inline_definitions && !f->attrs.always_inline))
        continue;
      if (!decls.needBody(*f))
        return;
      std::unique_ptr<Body> own(std::exchange(f->body, nullptr));
      f->is_emitted = has_changed = true;
      if (!f->is_available_externally || !callsItself(*f, *own))
        client.define(*f, *own);
      // What it is the first to use can have its place behind it, where it is emitted in this pass.
      if (read_used() && sort(deferred))
        i = std::ranges::find(deferred, f) - deferred.begin();
    }
  }
  for (Fn *f : deferred)
    delete std::exchange(f->body, nullptr);
  // #include <stdio.h>
  // FILE *f;  // Nothing else needs the members of struct _IO_FILE. They may add more classes.
  for (size_t i = 0; i != described.size() && !hasErrors() && !loud.has_failed; ++i)
    decls.complete(*described[i]);
}

// Whether other files cannot name the type. Arguments of templates do not count.
static bool hasNoLinkage(QualType t) {
  if (t->isRecord() || t->isEnum()) {
    const Decl &d = t->isRecord() ? static_cast<const Decl &>(*t->record) : *t->enumeration;
    for (const DeclScope *s = d.scope; s; s = s->parent)
      if (s->kind == DeclScope::Class && as<Record>(s->owner)->instance)
        return false;
    return !(t->isRecord() && t->record->instance) && !hasExternalName(d);
  }
  return std::ranges::any_of(t->params, hasNoLinkage) || (t.element() && hasNoLinkage(t.element()));
}

// [basic.link]/8: what is used has to be defined in this file if no other one can do it.
bool Unit::checkDefined(const Entity &e) {
  const auto *v = e.kind == DeclKind::Variable ? as<Var>(&e) : nullptr;
  // [dcl.inline]/6.
  if (v && v->is_inline && e.linkage == Linkage::External && !e.instance && !Templates::classAround(e.scope)) {
    loud.report(e.loc, "inline variable '" + qualifiedName(e) + "' is not defined");
    return loud.goOn();
  }
  const Record *const r = Templates::classAround(e.scope);
  if (!e.loc || !e.type || e.is_extern_c || diags.sources.isSystem(e.loc) ||
      (e.scope && Classes::isInternalScope(e.scope)) || (r && !r->instance && !hasExternalName(*r)) ||
      !(e.linkage == Linkage::External || e.instance || (r && r->instance)) || !hasNoLinkage(e.type))
    return true;
  const std::string name = v ? std::string(v->name->name) : operators.nameOf(e);
  // Others know these functions without a definition.
  if (!v && e.scope && e.scope->kind == DeclScope::Namespace &&
      std::ranges::count(
          std::array{"move", "forward", "forward_like", "move_if_noexcept", "as_const", "addressof", "__addressof"},
          name))
    return true;
  loud.report(e.loc, std::string(v ? "variable '" : "function '") + name +
                         "' is used but not defined in this translation unit, and cannot be defined in any other "
                         "translation unit because its type does not have linkage");
  return loud.goOn();
}

void Unit::completeInstances() {
  while (!num_readers && !instances.empty() && (!loud.has_failed || loud.goOn())) {
    Class &c = *instances.back();
    instances.pop();
    decls.checkInstance(c);
  }
}

void Unit::finish() {
  if (!options.lang.isCXX())
    return finishC();
  // What was used and got no definition.
  std::vector<const Entity *> undefined;
  size_t num_examined = 0;
  // Emits what is used, until that uses nothing new. False: too many errors.
  auto define_used = [&] {
    for (bool has_changed = true; has_changed && !loud.has_failed;) {
      if (hasErrors()) {
        has_changed = false;
      } else {
        emission.findDynamicInitializers(num_examined);
        // The order of the variables is that of their symbols in the object file and of their initializers. One whose
        // declaration nothing looked at before its first use was defined there, and takes its place in the source. Those
        // of templates are unordered and keep their order behind the others.
        auto place = [](const Entity *e) {
          const auto *v = e->kind == DeclKind::Variable ? &as<Var>(*e) : nullptr;
          return v && v->definition && !isOfTemplate(*v) ? v->definition : UINT32_MAX;
        };
        if (!std::ranges::is_sorted(unit.definitions, {}, place))
          std::ranges::stable_sort(unit.definitions, {}, place);
        has_changed = client.defineVariables(unit);
      }
      // What was used may use more.
      while (!client.first_uses.empty() && !loud.has_failed) {
        auto *e = const_cast<Entity *>(client.first_uses.back());
        client.first_uses.pop_back();
        has_changed = true;
        if (e->kind == DeclKind::Variable) {
          decls.emit(as<Var>(*e));
          if (!e->is_defined)
            undefined.push_back(e);
        } else if (e->kind == DeclKind::Function) {
          auto &f = as<Fn>(*e);
          if (f.is_deleted)
            loud.report(f.loc, "attempt to use a deleted function");
          decls.emit(f);
          if (f.is_extern_c && !f.is_emitted)
            useCDefinition(f);
          if (!f.is_emitted)
            undefined.push_back(&f);
        }
        if (hasErrors() && !loud.goOn())
          return false;
      }
      if (!has_changed && !hasErrors() && !key_functions.empty()) {
        // The stack is emptied from its end.
        std::ranges::stable_sort(key_functions, std::ranges::greater(), &Fn::loc);
        client.first_uses.insert(client.first_uses.end(), key_functions.begin(), key_functions.end());
        key_functions.clear();
        has_changed = true;
      }
      if (!has_changed && !hasErrors())
        has_changed = emission.emitInitializers();
      if (loud.has_failed && !loud.goOn())
        return false;
    }
    return true;
  };
  if (!define_used())
    return;
  if (!templates.checkInstantiated())
    return;
  if (!hasErrors())
    for (const Entity *e : undefined)
      if (!checkDefined(*e))
        return;
  if (!options.reads_all && !hasErrors())
    return;
  completeInstances();
  for (size_t i = 0; i != unnamed.size(); ++i) {
    const DeclTree *t = unnamed[i];
    Scratch scratch;
    Cx cx;
    cx.state = &scratch.state, cx.errors = &loud;
    Decl *const d = lookup.entityOf(cx, *t->symbol);
    if (d && t->kind == DeclTreeKind::Class && as<ClassTree>(t)->is_definition)
      decls.complete(as<Class>(*d));
    else if (d && d->kind == DeclKind::Template && templates.typed(as<Tmpl>(*d)))
      templates.addPartials(as<Tmpl>(*d));
    if (loud.has_failed && !loud.goOn())
      return;
  }
  unnamed.clear();
  for (ClassTree *t : std::exchange(class_patterns, {})) {
    decls.checkPattern(*t);
    if (loud.has_failed && !loud.goOn())
      return;
  }
  for (FunctionTree *t : std::exchange(patterns, {})) {
    decls.checkPattern(*t);
    if (loud.has_failed && !loud.goOn())
      return;
  }
  for (size_t i = 0; i != overriders.size(); ++i)
    if (const auto [f, g] = overriders[i]; !f->is_deleted && decls.isNoexcept(*g) && !decls.isNoexcept(*f)) {
      loud.report(f->loc, more_lax);
      if (!loud.goOn())
        return;
    }
  // Each may add others. Nobody can fix errors in headers of the system.
  emission.is_checking_unused = true;
  for (size_t i = 0; i != unchecked.size(); ++i) {
    decls.checkUnused(*unchecked[i]);
    if (loud.has_failed && !loud.goOn())
      return;
  }
  // An unused function can name a variable of a template, whose initializer has to run all the same:
  //   inline void unused() { Register<T>::bind(); }  // Register<T>::instance is constructed before main
  emission.is_checking_unused = false;
  if (emission.hasNewNames() && !hasErrors())
    define_used();
  initializes_for_unused =
      std::ranges::any_of(emission.named_by_unused, [](const Var *v) { return v->is_init_emitted; });
  client.first_uses.clear();
}
} // namespace lamvil::front
