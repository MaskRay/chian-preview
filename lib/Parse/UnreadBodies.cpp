//===- UnreadBodies.cpp - Errors in what nothing used ---------------------===//
// Functions are parsed when something uses them. The others are parsed here once everything is emitted, with the
// instances of templates that only they use, so that their errors are not lost. Nothing of this is lowered.
#include "HIR/Operands.h"
#include "Parse/Parser.h"

namespace lamvil {
using namespace hir;

// An error that lamvil does not know the feature is none of the program.
void Parser::forgetUnsupported() {
  if (failed() && !diags.unsupported_reason.empty())
    diags.has_failed = is_fatal = false, diags.unsupported_reason.clear(), diags.text.clear();
}

void Parser::noteUse(const Decl *d) {
  if (!d || !noted_uses.insert(d).second)
    return;
  if (d->kind == DeclKind::Function) {
    auto &f = const_cast<Function &>(static_cast<const Function &>(*d));
    if (!f.is_emitted && !(f.instance && f.instance->is_extern))
      unread_bodies.push_back(&f);
    // Where there is a constructor, there is the table of virtual functions.
    if (f.function_kind == FunctionKind::Constructor && isInTemplate(*f.parent))
      for (const Function *v : f.parent->virtual_functions)
        if (!v->is_pure)
          noteUse(v);
  } else if (d->kind == DeclKind::Variable) {
    auto &v = const_cast<Variable &>(static_cast<const Variable &>(*d));
    if (v.is_local || !(v.instance || (v.scope && v.scope->kind == DeclScope::Class)))
      return;
    instantiateVariable(v);
    ensureInitializer(v);
    if (!failed() && v.body && v.init != NodeId::None)
      noteUses(*v.body, v.init);
  }
}

// What the code of `n` and its operands uses. Nodes that nothing refers to are of operands that are not evaluated.
void Parser::noteUses(const Body &b, NodeId id) {
  if (id == NodeId::None || failed())
    return;
  const Node &n = b[id];
  auto destroy = [&](QualType type) {
    while (type->isArray())
      type = type.element();
    if (type->isRecord() && type->record->is_complete && !type->record->has_trivial_destructor)
      noteUse(type->record->destructor);
  };
  if (isExpression(n.kind) && n.type && !n.isLValue() && !n.is(NodeKind::Opaque))
    destroy(n.type);
  switch (n.kind) {
  case NodeKind::DeclRef:
  case NodeKind::MemberConstant:
  case NodeKind::VirtualCallee:
  case NodeKind::Construct:
    noteUse(targetOf(const_cast<Decl *>(n.decl)));
    break;
  case NodeKind::Delete:
    if (const QualType type = b[n.a].type; type->isPointer())
      destroy(type.element());
    noteUse(n.decl);
    break;
  case NodeKind::Destroy:
    noteUse(n.decl);
    break;
  case NodeKind::New:
    noteUse(b.news[uint32_t(n.a)].allocate), noteUse(b.news[uint32_t(n.a)].free);
    break;
  case NodeKind::Declare:
    if (static_cast<const Variable *>(n.decl)->type->isRecord() ||
        static_cast<const Variable *>(n.decl)->type->isArray())
      destroy(static_cast<const Variable *>(n.decl)->type);
    break;
  default:
    break;
  }
  forEachOperand(b, n, [&](NodeId operand) { noteUses(b, operand); });
}

// Default arguments of functions and initializers of fields that are not in templates, from those numbers on. Templates
// that they use are only instantiated for a use of the function or class.
void Parser::checkUnreadInitializers(size_t first_function, size_t first_field, bool is_local) {
  auto is_pattern = [](const DeclScope *s) {
    while (s && s->kind != DeclScope::Template)
      s = s->parent;
    return s;
  };
  for (size_t i = first_function; i != functions_with_defaults.size() && !failed(); ++i) {
    const Function &f = *functions_with_defaults[i].first;
    if (isInTemplate(f))
      continue;
    if (functions_with_defaults[i].second && !is_local) {
      Recovery recovery(*this);
      isNoexcept(f);
      if (failed())
        recovery.recover(/*stays=*/true);
    }
    for (Variable *p : f.params) {
      if (!p->default_token || p->type->is_dependent || is_pattern(p->init_scope) || failed())
        continue;
      Recovery recovery(*this);
      {
        ContextGuard guard(*this, t, p->init_scope, is_local);
        defaultArgument(*p, p->loc);
      }
      if (failed())
        recovery.recover(/*stays=*/true);
    }
    if (!is_local)
      forgetUnsupported();
  }
  functions_with_defaults.erase(functions_with_defaults.begin() + first_function, functions_with_defaults.end());
  for (size_t i = first_field; i != fields_with_values.size() && !failed(); ++i) {
    const Field &f = *fields_with_values[i];
    // An error ended its declaration.
    if (!f.scope)
      continue;
    Record &r = *static_cast<Record *>(f.scope->owner);
    if (isInTemplate(r) || !completeRecord(r) || !r.destructor)
      continue;
    Recovery recovery(*this);
    {
      // Any member function gives a meaning to `this`.
      ContextGuard guard(*this, t, &r.members, is_local);
      function = r.destructor;
      createThis(*function);
      defaultMemberValue(f, f.loc);
    }
    if (failed())
      recovery.recover(/*stays=*/true);
    if (!is_local)
      forgetUnsupported();
  }
  fields_with_values.resize(first_field);
  for (size_t i = 0; !is_local && i != static_members_with_values.size() && !failed(); ++i) {
    Variable &v = *static_members_with_values[i];
    // Of an instance, those of inline variables are only read for a use.
    const Record &r = *static_cast<const Record *>(v.scope->owner);
    if (isInTemplate(r) && (v.is_inline || !r.is_complete))
      continue;
    Recovery recovery(*this);
    ensureInitializer(v);
    if (ConstantValue value; !failed() && v.type->isInteger() && v.type.isConst() && !v.is_inline &&
                             v.init != NodeId::None && !constantOf(v, value))
      fail(v.loc, "in-class initializer for static data member is not a constant expression");
    if (failed())
      recovery.recover(/*stays=*/true);
    forgetUnsupported();
  }
  if (!is_local)
    static_members_with_values.clear();
}

void Parser::checkUnreadBodies() {
  // Each may add others.
  for (size_t i = 0; !failed(); ++i) {
    checkUnreadInitializers(0, 0, false);
    if (i == unread_bodies.size() || failed())
      return checkOverriders();
    Function &f = *unread_bodies[i];
    if (f.is_emitted || !f.loc || diags.sources.isSystem(f.loc))
      continue;
    Recovery recovery(*this);
    if (is_cxx)
      parseBodyOf(f);
    else if (f.body_token)
      readDeferred(f);
    if (!failed() && f.body) {
      noted_uses.insert(&f);
      noteUses(*f.body, f.body->root);
    }
    // As in emitFunction: constant expressions need the others.
    if (!f.is_constexpr && !f.keeps_body)
      delete std::exchange(f.body, nullptr);
    forgetUnsupported();
    if (failed())
      recovery.recover();
  }
}
} // namespace lamvil
