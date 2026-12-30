//===- TemplateChecks.cpp - Rules for declarations of templates -----------===//
#include "Parse/Parser.h"
#include "Parse/Templates.h"

namespace lamvil {
using namespace hir;

static std::string quoted(const Identifier *name) { return "'" + std::string(name->name) + "'"; }

// Whether objects of the class can be template arguments: everything in them is public.
static bool isStructural(QualType t) {
  while (t->isArray())
    t = t.element();
  if (!t->isRecord())
    return t->kind != TypeKind::RValueReference;
  const Record &r = *t->record;
  return r.is_literal &&
         std::all_of(r.bases.begin(), r.bases.end(),
                     [](const BaseClass &b) { return b.access == Access::Public && isStructural(b.record->type); }) &&
         std::all_of(r.fields.begin(), r.fields.end(), [](const Field *f) {
           return f->access == Access::Public && !f->is_mutable && isStructural(f->type);
         });
}

// The type of a parameter that is a value.
bool Parser::checkValueParam(QualType type, SourceLoc loc) {
  if (type->is_dependent || type->isInteger() || type->isPointer() || type->isLValueReference() ||
      type->isMemberPointer() || type->isNullPtr())
    return true;
  const bool is_cxx20 = options.lang.standard >= LangOptions::CXX20;
  if (containsAuto(type) || type->kind == TypeKind::TemplateId)
    return options.lang.standard >= LangOptions::CXX17 ||
           complain(loc, "'auto' not allowed in template parameter until C++17");
  if (type->kind == TypeKind::RValueReference)
    return complain(loc, "non-type template parameter has rvalue reference type '" + print(type) + "'");
  if (type->isVoid() || (type->isRecord() && !tryComplete(type)))
    return !failed() && complain(loc, "non-type template parameter has incomplete type '" + print(type) + "'");
  if (!type->isRecord() && !type->isFloat())
    return complain(loc, "a non-type template parameter cannot have type '" + print(type) + "'");
  if (!is_cxx20)
    return complain(loc, "a non-type template parameter cannot have type '" + print(type) + "' before C++20");
  if (type->isRecord() && !type->record->is_literal)
    return complain(loc, "non-type template parameter has non-literal type '" + print(type) + "'");
  return isStructural(type) ||
         complain(loc, "type '" + print(type) + "' of non-type template parameter is not a structural type");
}

// A declaration here does not have the name of a parameter of a template around it.
bool Parser::checkShadow(const Identifier *name, SourceLoc loc) {
  if (!name || !name->names_parameter)
    return true;
  // The class may know its members before they are declared.
  for (const DeclScope *s = names->kind == DeclScope::Class ? names->parent : names;
       s && s->kind != DeclScope::Namespace; s = s->parent) {
    if (s->replaces_parameters && !s->findKnown(name))
      return true;
    if (const Decl *d = s->findKnown(name))
      return s->kind != DeclScope::Template || d->kind == DeclKind::Function ||
             complain(loc, "declaration of " + quoted(name) + " shadows template parameter");
  }
  return true;
}

// A template does not have the name of one of its parameters.
bool Parser::checkOwnParams(const Identifier *name, SourceLoc loc, TemplateParams params) {
  return !name || !name->names_parameter ||
         std::ranges::none_of(params, [&](const TemplateParam &p) { return p.name == name; }) ||
         complain(loc, "declaration of " + quoted(name) + " shadows template parameter");
}

// Default arguments and packs, where the template is not one of functions.
bool Parser::checkParamList(TemplateParams params) {
  bool has_default = false;
  for (const TemplateParam &p : params) {
    has_default |= p.default_token != 0;
    if (has_default && !p.default_token && !p.is_pack)
      return complain(p.loc, "template parameter missing a default argument");
    if (p.is_pack && !p.is_fixed && &p != &params.back())
      return complain(p.loc, "template parameter pack must be the last template parameter");
  }
  return true;
}

// Default arguments where a declaration cannot have them.
bool Parser::checkNoDefaults(TemplateParams params, const char *message) {
  for (const TemplateParam &p : params)
    if (p.default_token)
      return complain(p.loc, message);
  return true;
}

// Two declarations of a template have the same parameters.
bool Parser::checkSameParams(TemplateParams old, TemplateParams own, SourceLoc loc, bool may_have_defaults) {
  if (old.size() != own.size())
    return failTo(own.size() ? own.back().loc : loc, std::string("too ") + (own.size() > old.size() ? "many" : "few") +
                                                         " template parameters in template redeclaration");
  for (size_t i = 0; i != own.size(); ++i) {
    const TemplateParam &a = old[i], &b = own[i];
    if (a.kind != b.kind)
      return failTo(b.loc, "template parameter has a different kind in template redeclaration");
    if (a.is_pack != b.is_pack)
      return failTo(b.loc, std::string("template ") + (a.kind == TemplateParam::Value ? "non-type" : "type") +
                               " parameter " +
                               (a.is_pack ? "conflicts with previous" : "pack conflicts with previous") + " template " +
                               (a.kind == TemplateParam::Value ? "non-type" : "type") + " parameter" +
                               (a.is_pack ? " pack" : ""));
    if (a.kind == TemplateParam::Value && !a.type->is_dependent && !b.type->is_dependent && !isSame(a.type, b.type))
      return failTo(b.loc, "template non-type parameter has a different type '" + print(b.type) +
                               "' in template redeclaration");
    if (a.kind == TemplateParam::Template && !checkSameParams(a.params, b.params, b.loc, true))
      return false;
    if (a.default_token && b.default_token && a.default_token != b.default_token && !may_have_defaults &&
        !complain(b.loc, "template parameter redefines default argument"))
      return false;
  }
  return true;
}

// Whether the arguments are the parameters of the template, one by one.
bool Parser::isOwnPattern(std::span<const TemplateArg> args, TemplateParams params) {
  if (args.size() != params.size())
    return false;
  for (size_t i = 0; i != args.size(); ++i) {
    const TemplateArg p = dependentArg(params[i], 0, i);
    const TemplateArg &a = args[i];
    if (a.kind != TemplateArg::Pack) {
      if (!(a == p))
        return false;
      continue;
    }
    TemplateArg e = p;
    e.is_expansion = true;
    if (e.kind == TemplateArg::Type)
      e.type = types.packExpansion(e.type);
    if (a.count != 1 || !(a.pack[0] == e))
      return false;
  }
  return true;
}

// Which parameters the arguments of a partial specialization say. Returns false if that is not known.
static bool findDeducible(const TemplateArg &a, TemplateParams params, std::vector<bool> &found);

static bool findDeducible(QualType t, TemplateParams params, std::vector<bool> &found) {
  if (!t->is_dependent || t->kind == TypeKind::DependentName)
    return true;
  if (t->kind == TypeKind::DependentTokens)
    return true;
  if (t->kind == TypeKind::TemplateParam) {
    if (uint32_t(t->count) < found.size())
      found[uint32_t(t->count)] = true;
    return true;
  }
  if (t->kind == TypeKind::TemplateId) {
    const auto *tmpl = static_cast<const Template *>(t->decl);
    if (tmpl->template_kind == Template::Alias)
      return false;
    if (tmpl->template_kind == Template::Param && tmpl->index < found.size())
      found[tmpl->index] = true;
  }
  return (!t.element() || findDeducible(t.element(), params, found)) &&
         std::all_of(t->params.begin(), t->params.end(), [&](QualType p) { return findDeducible(p, params, found); }) &&
         std::all_of(t->args.begin(), t->args.end(),
                     [&](const TemplateArg &x) { return findDeducible(x, params, found); });
}

static bool findDeducible(const TemplateArg &a, TemplateParams params, std::vector<bool> &found) {
  switch (a.kind) {
  case TemplateArg::Type:
    return findDeducible(a.type, params, found);
  case TemplateArg::Pack:
    return std::all_of(a.pack, a.pack + a.count, [&](const TemplateArg &e) { return findDeducible(e, params, found); });
  case TemplateArg::Tokens:
    if (a.param && a.param <= found.size()) {
      found[a.param - 1] = true;
      // Since C++17 also the type of the value.
      return findDeducible(params[a.param - 1].type, params, found);
    }
    return true;
  case TemplateArg::Template:
    if (const auto index = static_cast<const Template *>(a.decl)->index; a.value && index < found.size())
      found[index] = true;
    return true;
  default:
    return true;
  }
}

// "template <class T> friend void A<T>::f()": of which class, with parameters that instances of it show.
bool Parser::checkFriendMember(QualType scope, const ParamLists &l, SourceLoc loc) {
  // The types have only the numbers of the parameters. `level`: the list behind that of this class.
  auto text_of = [&](auto &self, QualType t, size_t level) -> std::string {
    const bool is_nested = t->kind == TypeKind::DependentName, has_args = !t->args.empty();
    if (!is_nested && t->kind != TypeKind::TemplateId)
      return print(t);
    level -= has_args;
    std::string text = is_nested ? self(self, t.element(), level) + (has_args ? "::template " : "::") : "";
    text += is_nested ? t->name->name : t->decl->name->name;
    for (const TemplateArg &a : t->args) {
      text += &a == t->args.data() ? "<" : ", ";
      const Identifier *name = nullptr;
      if (a.kind == TemplateArg::Type && a.type->kind == TypeKind::TemplateParam && level < l.lists.size() &&
          uint32_t(a.type->count) < l.lists[level].size())
        name = l.lists[level][uint32_t(a.type->count)].name;
      text += name ? std::string(name->name) : hir::print({&a, 1});
    }
    return has_args ? text + '>' : text;
  };
  // A<T>::A is the class itself.
  if (const QualType outer = scope->kind == TypeKind::DependentName ? scope.element() : QualType();
      outer && outer->kind == TypeKind::TemplateId && scope->args.empty() && scope->name == outer->decl->name)
    scope = outer;
  if (scope->kind == TypeKind::TemplateParam)
    return failTo(loc, "friend declaration does not name a member of a class template specialization");
  const bool is_nested = scope->kind == TypeKind::DependentName;
  if (is_nested ? scope->args.empty() : scope->kind != TypeKind::TemplateId)
    return !is_nested ||
           failTo(loc, "'" + text_of(text_of, scope, l.lists.size()) + "' does not name a class template");
  // The list behind those of the scope is that of the member.
  size_t num_lists = 0, num_undeduced = 0;
  for (QualType s = scope; s; s = s->kind == TypeKind::DependentName ? s.element() : QualType())
    num_lists += !s->args.empty();
  num_lists = std::min(num_lists, l.lists.size());
  const bool is_plain = std::all_of(scope->args.begin(), scope->args.end(), [](const TemplateArg &a) {
    return a.kind == TemplateArg::Type && a.type->kind == TypeKind::TemplateParam;
  });
  // All lists have the same numbers, so nothing is known if a type could name parameters of several.
  if (num_lists > 1 && !is_plain)
    return true;
  for (size_t i = 0; i != num_lists; ++i) {
    std::vector<bool> found(l.lists[i].size());
    if (i + 1 == num_lists)
      for (const TemplateArg &a : scope->args)
        if (!findDeducible(a, l.lists[i], found))
          return true;
    num_undeduced += std::count(found.begin(), found.end(), false);
  }
  return !num_undeduced ||
         failTo(loc, std::string("template parameter") + (num_undeduced == 1 ? "" : "s") +
                         " of friend declaration cannot be deduced from '" + text_of(text_of, scope, num_lists) + "'");
}

// The concept `tmpl` in front of a parameter that is a type. `p` to `after`: its name and arguments.
bool Parser::checkTypeConcept(const Template &tmpl, const Token *p, const Token *after) {
  if (tmpl.params.empty() || tmpl.params[0].kind != TemplateParam::Type)
    return tmpl.params.empty() || complain(p->loc, "concept named in type constraint is not a type concept");
  size_t num_given = 1, num_required = 0;
  while (p != after && !p->is(Tok::Less))
    ++p;
  if (p != after && !p[1].is(Tok::Greater)) {
    if (ellipsisAfter(p + 1))
      return true;
    do {
      p = endOfTemplateArg(p + 1);
      ++num_given;
    } while (p->is(Tok::Comma) && !ellipsisAfter(p + 1));
    if (p->is(Tok::Comma))
      return true;
  }
  for (const TemplateParam &q : tmpl.params)
    num_required += !q.is_pack && !q.default_token;
  return num_given >= num_required ||
         complain(t->loc, quoted(tmpl.name) + " requires more than " + std::to_string(num_given) +
                              " template argument" + (num_given == 1 ? "" : "s") +
                              "; provide the remaining arguments explicitly to use it here");
}

// What a partial specialization says: something for the template, about all of its own parameters.
bool Parser::checkPartial(const Template &primary, const Template &partial, SourceLoc loc) {
  const char *const kind = primary.template_kind == Template::Class ? "class" : "variable";
  if (!checkNoDefaults(partial.params, primary.template_kind == Template::Class
                                           ? "default template argument in a class template partial specialization"
                                           : "default template argument in a variable template partial specialization"))
    return false;
  if (std::none_of(partial.pattern.begin(), partial.pattern.end(),
                   [](const TemplateArg &a) { return a.isDependent(); }))
    return complain(loc, "partial specialization of " + quoted(primary.name) +
                             " does not use any of its template parameters");
  const bool is_constrained = partial.requires_token || partial.has_constraint;
  if (!is_constrained && isOwnPattern(partial.pattern, primary.params) && primary.is_defined && partial.is_defined &&
      !complain(loc, "redefinition of " + quoted(primary.name)))
    return false;
  if (!is_constrained && isOwnPattern(partial.pattern, primary.params))
    return failTo(loc, std::string(kind) +
                           " template partial specialization does not specialize any template argument; to define the "
                           "primary template, remove the template argument list");
  // template <class T, T N> struct A; template <class T> struct A<T, 1>;
  for (size_t i = 0; i != std::min(primary.params.size(), partial.pattern.size()); ++i)
    if (const TemplateParam &p = primary.params[i];
        p.kind == TemplateParam::Value && p.type->kind == TypeKind::TemplateParam && p.type->count < i &&
        partial.pattern[i].kind == TemplateArg::Integer && partial.pattern[p.type->count].isDependent())
      return complain(loc, "non-type template argument specializes a template parameter with dependent type '" +
                               print(p.type) + "'");
  std::vector<bool> found(partial.params.size());
  bool is_known = true;
  for (const TemplateArg &a : partial.pattern)
    is_known &= findDeducible(a, partial.params, found);
  if (is_known && std::find(found.begin(), found.end(), false) != found.end())
    return complain(loc, std::string(kind) +
                             " template partial specialization contains a template parameter that cannot "
                             "be deduced; this partial specialization will never be used");
  return isMoreSpecializedThanPrimary(partial) ||
         complain(loc, std::string(kind) +
                           " template partial specialization is not more specialized than the primary template");
}

// A new template with the name of something else. Returns whether the name is free.
bool Parser::checkNameOfTemplate(const DeclScope &scope, Identifier *name, Template::Kind kind, SourceLoc loc) {
  for (const Decl *d = find(const_cast<DeclScope &>(scope), name); d; d = d->next) {
    if (d->kind == DeclKind::Using || d->is_hidden)
      continue;
    const bool is_overload = kind == Template::Function || kind == Template::Variable;
    if (d->kind == DeclKind::Template ? static_cast<const Template *>(d)->template_kind == kind
                                      : is_overload && ((kind == Template::Function && d->kind == DeclKind::Function) ||
                                                        d->kind == DeclKind::Record || d->kind == DeclKind::Enum))
      continue;
    return failTo(loc, "redefinition of " + quoted(name) + " as different kind of symbol");
  }
  return true;
}

// A specialization or instantiation is in a namespace around that of the template.
bool Parser::checkNamespaceOf(const Decl &tmpl, const char *what, SourceLoc loc) {
  const DeclScope *home = tmpl.scope;
  while (home && home->kind != DeclScope::Namespace)
    home = home->parent;
  for (const DeclScope *s = home; s; s = s->parent)
    if (s == &enclosingNamespace())
      return true;
  return !home || !home->owner ||
         complain(loc, std::string(what) + " of " + quoted(tmpl.name) + " not in a namespace enclosing " +
                           quoted(home->owner->name));
}

// Another declaration of a concept or of an alias.
bool Parser::checkRedefinition(const Template &old, const Template &tmpl, SourceLoc loc) {
  if (!checkSameParams(old.params, tmpl.params, loc, false))
    return false;
  auto text_of = [&](const Template &x) {
    const Token *const p = &tokens[x.first_token], *end = p;
    while (!end->is(Tok::Semi) && !end->is(Tok::Eof))
      end = end->is(Tok::LParen) || end->is(Tok::LBracket) || end->is(Tok::LBrace) ? afterBracket(end) : end + 1;
    return textWithNumbers(p, end, x.params);
  };
  const bool is_same = text_of(old) == text_of(tmpl);
  if (tmpl.template_kind == Template::Concept)
    return failTo(loc, is_same ? "redefinition of " + quoted(tmpl.name)
                               : "redefinition of concept " + quoted(tmpl.name) +
                                     " with different template parameters or requirements");
  if (is_same)
    return true;
  auto type_of = [&](const Template &x) {
    std::vector<TemplateArg> args;
    for (size_t i = 0; i != x.params.size(); ++i)
      args.push_back(dependentArg(x.params[i], 0, i));
    InstantiationGuard guard(*this, x.first_token, bindArguments(x.outer, x.params, args), true);
    is_signature = true;
    return parseTypeName();
  };
  const QualType a = type_of(old), b = failed() ? a : type_of(tmpl);
  // Expressions may be written differently.
  return !failed() && (isSame(a, b) || !isPattern(a) || !isPattern(b) ||
                       complain(loc, "type alias template redefinition with different types ('" + print(b) + "' vs '" +
                                         print(a) + "')"));
}
} // namespace lamvil
