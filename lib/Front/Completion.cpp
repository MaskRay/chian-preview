//===- Completion.cpp - The names that fit at a cursor --------------------===//
#include "Front/Parser.h"
#include "Front/References.h"
#include "Front/Waiting.h"
#include <algorithm>

namespace lamvil::front {
// Adds the names that the scope declares, also in declarations that wait.
static void addNames(const Scope &s, std::vector<const Identifier *> &names) {
  for (const Symbol *newest : s.table)
    for (const Symbol *symbol = newest; symbol; symbol = symbol->prev)
      if (!symbol->is_hidden) {
        names.push_back(symbol->name);
        break;
      }
  if (s.waiting)
    for (const auto &link : s.waiting->outline.links)
      names.push_back(link.name);
}

// With those of inline namespaces and using-directives.
static void addNamespace(const Scope &s, std::vector<const Identifier *> &names, std::vector<const Scope *> &visited) {
  if (std::ranges::find(visited, &s) != visited.end())
    return;
  visited.push_back(&s);
  addNames(s, names);
  for (const Nominated &n : s.nominated())
    addNamespace(*n.scope, names, visited);
}

void Parser::addMembers(Class &c, std::vector<const Identifier *> &names) {
  u.decls.complete(c);
  if (const ClassTree *const t = c.tree ? c.tree->definition : nullptr; t && t->inner)
    addNames(*t->inner, names);
  for (const hir::BaseClass &b : c.bases)
    addMembers(as<Class>(*b.record), names);
}

// Those of a class that depends on parameters, and of its bases as far as they can be guessed.
static void addLikelyMembers(References &guess, const ClassTree &c, std::vector<const Identifier *> &names) {
  // template <class... T> struct S : S<T>... {}
  std::vector<const ClassTree *> classes{&c};
  for (size_t i = 0; i != classes.size(); ++i) {
    if (classes[i]->inner)
      addNames(*classes[i]->inner, names);
    for (const BaseTree &b : classes[i]->bases)
      if (const ClassTree *const base = guess.likelyClassOf(b); base && !contains(classes, base))
        classes.push_back(base);
  }
}

void Parser::complete(std::vector<const Identifier *> &names) {
  // Constructors, conversion functions and the like have names in braces.
  std::erase_if(names, [](const Identifier *id) { return !id || id->name.starts_with('{'); });
  std::ranges::sort(names, {}, &Identifier::name);
  const auto rest = std::ranges::unique(names);
  names.erase(rest.begin(), rest.end());
  u.client.complete(names);
  u.has_completed = true;
  completeCall();
}

static std::string textOf(const Unit &u, uint32_t base, const Extent &extent) {
  std::string s;
  for (uint32_t i = extent.first; i <= extent.last; ++i) {
    const Token &t = u.tokens[base + i];
    s += s.empty() || !(t.flags & (Token::LeadingSpace | Token::StartOfLine)) ? "" : " ";
    s += isPunctuator(t.kind) ? spelling(t.kind) : textOf(t);
  }
  return s;
}

// As it is written, with a space behind a name, if it is a name or a builtin type with any * and &. Otherwise "".
static std::string textOf(const Unit &u, uint32_t base, const TypeTree &type) {
  const char *mark = type.kind == TypeTreeKind::Pointer           ? "*"
                     : type.kind == TypeTreeKind::LValueReference ? "&"
                     : type.kind == TypeTreeKind::RValueReference ? "&&"
                                                                  : nullptr;
  if (mark) {
    const std::string element = textOf(u, base, *type.element);
    return element.empty() ? "" : element + mark;
  }
  if (type.kind == TypeTreeKind::Qualified && type.quals == QualType::Const) {
    const std::string element = textOf(u, base, *type.element);
    return element.empty() ? "" : element.back() == ' ' ? "const " + element : element + "const ";
  }
  const bool is_builtin = type.kind == TypeTreeKind::Builtin && type.builtin != TypeKind::BitInt;
  if (type.kind != TypeTreeKind::Name && !is_builtin)
    return "";
  return std::string(type.quals & QualType::Const ? "const " : "") +
         (is_builtin ? hir::print(u.types.get(type.builtin), u.options.lang.isCXX()) : textOf(u, base, type.extent)) +
         " ";
}

// "int f(int a, char b = 'x')", as the first declaration of the function has it, without specifiers. `tree` is null for
// an implicit function and a pointer to a function, `type` if it is not known.
static hir::Signature describe(const Unit &u, const Function *f, const FunctionTree *tree, QualType type,
                               const std::string &name, bool is_constructor) {
  const bool is_cxx = u.options.lang.isCXX();
  // The parameters of a lambda or function that is being read belong to no type yet.
  const size_t n = type ? type->params.size() : tree->params.size();
  const bool is_variadic = type ? type->is_variadic : tree->type && tree->type->function->is_variadic;
  const bool has_pack =
      type ? n && type->params.back()->kind == TypeKind::PackExpansion : n && tree->params[n - 1]->is_pack;
  hir::Signature s{f, name + "(", {}, is_variadic || has_pack};
  for (size_t i = 0; i != n; ++i) {
    s.text += i ? ", " : "";
    const uint32_t first = s.text.size();
    s.text += tree && tree->params.size() == n ? textOf(u, tree->base, tree->params[i]->extent)
                                               : hir::print(type->params[i], is_cxx);
    s.params.push_back({first, uint32_t(s.text.size())});
  }
  s.text += !is_variadic ? ")" : n ? ", ...)" : "...)";
  if (is_constructor)
    return s;
  const TypeTree *const result = tree && tree->type ? tree->type->element : nullptr;
  const std::string written = result ? textOf(u, tree->base, *result) : "";
  const std::string whole = written.empty() && type ? hir::printDeclaration(type.element(), s.text, is_cxx)
                                                    : (written.empty() ? "auto " : written) + s.text;
  const size_t at = whole.find(s.text);
  for (auto &[first, last] : s.params)
    first += at, last += at;
  s.text = whole;
  return s;
}

// What the analysis finds for the call. Empty if it cannot know the functions, e.g. if they depend on parameters.
std::vector<hir::Signature> Parser::signaturesOf(const OpenCall &call) {
  std::vector<hir::Signature> signatures;
  Errors errors(u);
  Scratch scratch;
  Cx outline;
  outline.state = &scratch.state, outline.errors = &errors, outline.base = &tokens[base];
  outline.ignores_access = true;
  if ((call.callee ? call.callee->mask : call.constructed->mask) & ~UsesFrame ||
      (function && !u.decls.enterOutline(outline, *function)))
    return signatures;
  const UnevaluatedOperand operand(u.operators, outline);
  const Cx &cx = operand.cx;
  const SourceLoc loc = call.begin->loc;
  SmallVector<Decl *> found;
  QualType type, object;
  bool has_template_args = false;
  if (call.callee) {
    const NodeId callee = u.exprs.check(cx, *call.callee);
    if (callee == Bad)
      return signatures;
    const Node n = cx.node(callee);
    if (n.is(NodeKind::OverloadSet)) {
      const Overloads o = u.overloads[uint32_t(n.b)];
      has_template_args = o.has_args;
      object = n.a == NodeId::None ? QualType() : cx.typeOf(n.a);
      u.overloading.collectOverloads(o.decls, found);
      if (o.name && !(found.size() && found[0]->scope && found[0]->scope->kind == DeclScope::Class)) {
        SmallVector<NodeId> args;
        for (const ExprTree *arg : call.args)
          if (const NodeId value = arg->mask & ~UsesFrame ? Bad : u.exprs.check(cx, *arg); value != Bad)
            args.push_back(value);
        SmallVector<Decl *> by_args;
        u.lookup.byArguments(cx, *o.name, args, by_args);
        u.overloading.addOverloads(by_args, found);
      }
    } else if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Function) {
      found.push_back(const_cast<Decl *>(n.decl));
    } else {
      type = object = cx.typeOf(callee);
      SmallVector<Decl *> members;
      if (type->isRecord() && u.nodes.requireComplete(cx, type, loc))
        u.lookup.findMembers(cx, as<Class>(*type->record), u.lookup.special("operator()"), members, loc);
      u.overloading.collectOverloads(members, found);
    }
  } else if (const QualType whole = u.type_trees.of(cx, *call.constructed);
             whole && whole->isRecord() && u.nodes.requireComplete(cx, whole, loc)) {
    u.init.constructorsOf(*whole->record, found);
  }
  for (const Decl *d : found) {
    const Function *const f = u.overloading.signatureOf(*d);
    if (!f)
      continue;
    const bool is_constructor = f->function_kind == FunctionKind::Constructor;
    // A const object only has its const members, and f<int>( only means templates.
    const bool has_object = f->parent && !is_constructor && !f->is_static_member && !f->hasExplicitObject();
    if ((has_template_args && d->kind != DeclKind::Template) ||
        (object && has_object && object.quals() & ~f->type->method_quals))
      continue;
    signatures.push_back(describe(u, f, as<Fn>(f)->tree, f->type,
                                  is_constructor ? std::string(f->parent->name->name) : u.operators.nameOf(*f),
                                  is_constructor));
  }
  if (type && type->isPointer())
    type = type.element();
  if (type && type->isFunction())
    signatures.push_back(describe(u, nullptr, nullptr, type, "", false));
  return signatures;
}

// The functions that the innermost call around the cursor can mean.
void Parser::completeCall() {
  const OpenCall *const call = open_call;
  if (!call)
    return;
  // The cursor can be in a lambda or a list in braces.
  for (const Token *p = call->begin; p < u.cursor; ++p)
    if (p->is(Tok::LBrace) && (p = after(p)) > u.cursor)
      return;
  std::vector<hir::Signature> signatures = signaturesOf(*call);
  if (signatures.empty()) {
    References guess(u);
    const auto functions =
        call->callee ? guess.likelyFunctionsOf(*call->callee) : guess.likelyConstructorsOf(*call->constructed);
    for (const FunctionTree *f : functions) {
      const Scope *in = f->scope;
      // A constructor template is in the scope of its parameters.
      while (!call->callee && in->kind != Scope::Class)
        in = in->parent;
      const Identifier *const id = call->callee ? f->name : as<ClassTree>(in->owner)->name;
      signatures.push_back(describe(u, nullptr, f, {}, id ? std::string(id->name) : "", !call->callee));
    }
  }
  const size_t num_args = call->args.size();
  std::erase_if(signatures,
                [&](const hir::Signature &s) { return num_args && num_args >= s.params.size() && !s.takes_more; });
  u.client.overloads(signatures, num_args);
}

// E. or E->
void Parser::completeMember(const ExprTree &object, bool is_arrow) {
  auto *value = const_cast<ExprTree *>(&object);
  if (is_arrow) {
    ExprTree *const e = exprTree(ExprKind::Unary, t, t, value);
    e->op = Tok::Star;
    value = e;
  }
  TypeTree type;
  type.kind = TypeTreeKind::Decltype, type.value = value, type.mask = value->mask, type.extent = value->extent;
  QualType known = knownType(type);
  if (known && known->isReference())
    known = known.element();
  std::vector<const Identifier *> names;
  References guess(u);
  if (known && known->isRecord()) {
    addMembers(as<Class>(*known->record), names);
  } else if (object.kind == ExprKind::This) {
    const Scope *s = scope;
    while (s && !(s->kind == Scope::Class && !as<ClassTree>(s->owner)->is_lambda))
      s = s->parent;
    if (s)
      addLikelyMembers(guess, *as<ClassTree>(s->owner), names);
  } else if (const ClassTree *const c = known ? nullptr : guess.likelyClassOf(object, is_arrow)) {
    addLikelyMembers(guess, *c, names);
  }
  complete(names);
}

// `r`: what is in front of "::", or null for a name without that.
void Parser::completeName(const ScopeRef *r) {
  std::vector<const Identifier *> names;
  std::vector<const Scope *> visited;
  References guess(u);
  auto add_class = [&](const ClassTree &c, Class *instance) {
    Scratch scratch;
    Errors errors(u);
    Cx cx;
    cx.state = &scratch.state, cx.errors = &errors;
    if (!instance && !c.is_templated)
      instance = u.lookup.classOfTree(cx, c);
    if (instance)
      addMembers(*instance, names);
    else
      addLikelyMembers(guess, c.definition ? *c.definition : c, names);
  };
  if (r) {
    if (r->kind == ScopeRef::Namespace)
      addNamespace(*r->space, names, visited);
    else if (r->kind == ScopeRef::Instance)
      addMembers(*r->cls, names);
    else if (r->kind == ScopeRef::Enum && r->enumeration->definition && r->enumeration->definition->inner)
      addNames(*r->enumeration->definition->inner, names);
    else if (r->tree)
      add_class(*r->tree, nullptr);
    return complete(names);
  }
  for (const Scope *s = scope; s; s = s->parent) {
    const Scope &in = s->real() ? *s->real() : *s;
    if (in.kind == Scope::Class && in.owner)
      add_class(*as<ClassTree>(in.owner), s->instance());
    else
      addNamespace(in, names, visited);
  }
  complete(names);
}

// for (auto &v : range) has no initializer: if the cursor is in the loop, v gets *range.begin(), or *range for an
// array.
void Parser::initializeElement(ExprTree *range, ShortSpan<ExprTree *const> &init, InitStyle &style) {
  const Token *const body = t + 1, *end = body;
  if (!body->is(Tok::LBrace))
    while (!end->is(Tok::Semi) && !end->is(Tok::Eof))
      ++end;
  if (!at(Tok::RParen) || !u.hasCursor(body, body->is(Tok::LBrace) ? &tokens[body->match] : end))
    return;
  TypeTree type;
  type.kind = TypeTreeKind::Decltype, type.value = range, type.mask = range->mask, type.extent = range->extent;
  QualType known = knownType(type);
  if (known && known->isReference())
    known = known.element();
  ExprTree *value = range;
  if (!known || !known->isArray()) {
    NameTree *const n = make<NameTree>(t, t);
    n->id = &u.identifiers.get("begin"), n->from = scope, n->order = u.num_orders;
    value = exprTree(ExprKind::Member, t, t, range);
    value->op = Tok::Dot, value->name = n;
    value = exprTree(ExprKind::Call, t, t, value);
  }
  value = exprTree(ExprKind::Unary, t, t, value);
  value->op = Tok::Star;
  init = save(std::vector<ExprTree *>{value}), style = InitStyle::Copy;
}
} // namespace lamvil::front
