//===- Identity.cpp - What files agree on for a declaration ---------------===//
// Declaration::id is the hash of a key: the scope, the name and what overloads and specializations differ in, as the
// trees of the first declaration have them. Aliases are looked through; what depends on template parameters is the
// tokens, with the parameters numbered.
#include "Front/References.h"

namespace lamvil::front {
using hir::Declaration;

// Aliases of aliases are not followed beyond this.
constexpr unsigned max_depth = 32;

// FNV-1a, which does not change with the build or the run.
static uint64_t hashOf(std::string_view s) {
  uint64_t h = 0xcbf29ce484222325;
  for (const unsigned char c : s)
    h = (h ^ c) * 0x100000001b3;
  return h;
}

// The key of each type, from `start` on, is at most this: types that name others twice would double it at each step.
// Every type is cut the same way, so that an alias agrees with the same type written out.
static void shorten(std::string &key, size_t start) {
  if (key.size() - start <= 64)
    return;
  const uint64_t hash = hashOf(std::string_view(key).substr(start));
  key.resize(start);
  key += '#' + std::to_string(hash) + ' ';
}

// Declared in a function.
static bool isLocal(const Scope *s) {
  while (s && s->kind != Scope::Block && s->kind != Scope::Params)
    s = s->parent;
  return s;
}

static bool isNamespaceScope(const Scope *s) {
  while (s && s->kind == Scope::TemplateParams)
    s = s->parent;
  return s && s->kind == Scope::Namespace;
}

uint64_t References::identifyMacro(const PreprocessingRecord::Definition &macro) const {
  std::string key = "#define ";
  fileKey(macro.loc, key);
  key += macro.name->name;
  return hashOf(key);
}

void References::placeKey(SourceLoc loc, std::string &out) const {
  const PresumedLoc p = u.diags.sources.presumedAsWritten(loc);
  out += p.file;
  out += ':' + std::to_string(p.line) + ':' + std::to_string(p.column) + ' ';
}

void References::fileKey(SourceLoc loc, std::string &out) const {
  out += '@';
  out += u.diags.sources.presumed(loc).file;
  out += ' ';
}

void References::paramKey(const Symbol &param, std::string &out) const {
  out += '$' + std::to_string(param.depth) + '.' + std::to_string(param.slot) + ' ';
}

void References::tokenKey(uint32_t first, uint32_t last, std::string &out) const {
  for (uint32_t i = first; i <= last; ++i) {
    const Token &t = u.tokens[i];
    const auto it = t.is(Tok::Identifier) ? param_names.find(t.ident) : param_names.end();
    if (it != param_names.end()) {
      out += it->second;
    } else {
      out += spellingOf(t);
      out += ' ';
    }
  }
}

void References::scopeKey(const Scope *s, SourceLoc loc, std::string &out) {
  while (s && s->kind == Scope::TemplateParams)
    s = s->parent;
  if (!s || (s->kind == Scope::Namespace && !s->parent))
    return;
  if (s->kind == Scope::Class) {
    classKey(*as<ClassTree>(s->owner), out);
  } else if (s->kind == Scope::Enum) {
    enumKey(*as<EnumTree>(s->owner), out);
  } else {
    scopeKey(s->parent, loc, out);
    if (s->entity() && s->entity()->name)
      out += s->entity()->name->name;
    else
      fileKey(loc, out);
  }
  out += "::";
}

// A specialization of a member, `template <> struct H<int>::R`, names its class with the arguments.
bool References::specializedScopeKey(const DeclTree &t, uint32_t base, std::string &out) {
  const NameTree *const q = specializations.contains(&t) ? t.qualified() : nullptr;
  if (!q || !q->scope() || !q->scope()->symbol || q->scope()->symbol->kind == SymbolKind::Namespace)
    return false;
  nameKey(*q->scope(), base, out);
  out += "::";
  return true;
}

void References::classKey(const ClassTree &c, std::string &out) {
  // What specializes no template is the specialization of a member, below.
  if (const TemplateTree *const t = c.tmpl;
      t && t->is_specialization && t->primary && t->primary->tree && t->primary->tree->kind == DeclTreeKind::Template) {
    const DeclTree *const primary = patternOf(*t->primary);
    if (primary && primary->kind == DeclTreeKind::Class) {
      if (specializedScopeKey(c, c.base, out) && c.name) {
        out += 'T';
        out += c.name->name;
      } else {
        classKey(*as<ClassTree>(primary), out);
      }
      argsKey(t->args, c.base, out, as<ClassTree>(primary)->tmpl);
      return;
    }
  }
  const Scope *const s = c.symbol ? c.symbol->scope : c.scope;
  const auto it = c.name ? typedef_names.end() : typedef_names.find(&c);
  const Identifier *const name = it != typedef_names.end() ? it->second : c.name;
  if (!name || isLocal(s))
    return placeKey(locOf(c), out);
  if (!specializedScopeKey(c, c.base, out))
    scopeKey(s, locOf(c), out);
  out += 'T';
  out += name->name;
}

void References::enumKey(const EnumTree &e, std::string &out) {
  const Scope *const s = e.symbol ? e.symbol->scope : e.scope;
  const auto it = e.name ? typedef_names.end() : typedef_names.find(&e);
  const Identifier *const name = it != typedef_names.end() ? it->second : e.name;
  if (isLocal(s) || (!name && e.enumerators.empty()))
    return placeKey(locOf(e), out);
  scopeKey(s, locOf(e), out);
  // Without a name, the first enumerator tells it from the others of the scope, wherever the file is.
  out += name ? 'T' : 'E';
  out += name ? name->name : e.enumerators.front()->name->name;
}

void References::argKey(const ArgTree &a, uint32_t base, std::string &out) {
  if (a.type)
    typeKey(a.type, base, out);
  else if (a.value)
    tokenKey(base + a.value->extent.first, base + a.value->extent.last, out);
  else if (a.tmpl)
    nameKey(*a.tmpl, base, out);
  out += a.is_expansion ? "...," : ",";
}

// The parameter with a default at `i`, on whichever declaration of the template has it.
static const TemplateParamTree *defaultAt(const TemplateTree &of, size_t i) {
  const TemplateTree *t = &of;
  while (t->previous)
    t = t->previous;
  for (t = t->last ? t->last : t; t; t = t->previous)
    if (i < t->params.size() && t->params[i]->has_default)
      return t->params[i];
  return nullptr;
}

// `of`: the class template that the arguments are for, whose defaults stand for those that are left out.
void References::argsKey(std::span<const ArgTree> args, uint32_t base, std::string &out, const TemplateTree *of) {
  out += '<';
  for (const ArgTree &a : args)
    argKey(a, base, out);
  for (size_t i = args.size(); of && i < of->params.size(); ++i)
    if (const TemplateParamTree *const p = defaultAt(*of, i))
      argKey(p->default_arg, p->base, out);
  out += '>';
}

void References::noteParams(const TemplateTree *t) {
  if (t)
    for (const TemplateParamTree *p : t->params)
      if (p->symbol && p->name) {
        std::string key;
        paramKey(*p->symbol, key);
        param_names.try_emplace(p->name, std::move(key));
      }
}

// Those of the classes around.
void References::noteParams(const Scope *s) {
  for (; s; s = s->parent)
    if (s->kind == Scope::Class)
      noteParams(as<ClassTree>(s->owner)->tmpl);
}

// The type that `t` means behind the aliases that it names, and the qualifiers on the way.
References::Underlying References::underlyingOf(const TypeTree *t, uint32_t base) {
  Underlying u = {t, base, 0, nullptr};
  for (unsigned depth = 0; u.type; ++depth) {
    u.quals |= u.type->quals;
    while (u.type->kind == TypeTreeKind::Qualified && u.type->element)
      u.type = u.type->element, u.quals |= u.type->quals;
    if (u.type->kind != TypeTreeKind::Name || depth == max_depth || key_depth == max_depth)
      break;
    // A member of what depends on parameters can be anything.
    const NameTree &n = *u.type->name;
    if (n.isQualified() && n.mask & ~UsesFrame)
      break;
    num_steps = max_steps;
    const Symbol *const s = symbolOf(n);
    if (!s)
      break;
    const Symbol &first = firstOf(*s);
    const DeclTree *const of = patternOf(first);
    if (!of || of->kind != DeclTreeKind::Typedef || first.tree != of || !as<TypedefTree>(of)->type)
      break;
    u.type = as<TypedefTree>(of)->type, u.base = of->base, u.alias_scope = first.scope;
  }
  return u;
}

// The key of what an alias stands for, made once: else aliases that name others twice would take time that doubles at
// each step.
const std::string &References::aliasedKey(const Underlying &u) {
  const auto [it, is_new] = alias_keys.try_emplace(u.type);
  std::string &key = it->second;
  if (!is_new)
    return key;
  // The same from wherever it is named: with the parameters around the alias.
  auto outer = std::exchange(param_names, {});
  noteParams(u.alias_scope);
  ++key_depth;
  std::string made;
  bareKey(*u.type, u.base, made);
  shorten(made, 0);
  --key_depth;
  param_names = std::move(outer);
  key = std::move(made);
  return key;
}

// The class, enumeration or alias template that a name means, with its arguments.
void References::nameKey(const NameTree &n, uint32_t base, std::string &out) {
  auto written = [&] { tokenKey(base + n.extent.first, base + n.extent.last, out); };
  num_steps = max_steps;
  const Symbol *const s = symbolOf(n);
  if (s && s->tree && s->tree->kind == DeclTreeKind::TemplateParam) {
    paramKey(*s, out);
    if (n.has_args)
      argsKey(n.args(), base, out);
    return;
  }
  // A member of what depends on parameters can be anything.
  if (!s || key_depth == max_depth || (n.isQualified() && n.mask & ~UsesFrame))
    return written();
  const Symbol &first = firstOf(*s);
  const DeclTree *const of = patternOf(first);
  if (!of)
    return written();
  if (of->kind == DeclTreeKind::Class) {
    classKey(*as<ClassTree>(of), out);
  } else if (of->kind == DeclTreeKind::Enum) {
    enumKey(*as<EnumTree>(of), out);
  } else if (of->kind == DeclTreeKind::Typedef && first.tree == of && as<TypedefTree>(of)->type) {
    ++key_depth;
    typeKey(as<TypedefTree>(of)->type, of->base, out);
    --key_depth;
    return;
  } else if (of->kind == DeclTreeKind::Typedef && of->name) {
    scopeKey(first.scope, locOf(*of), out);
    out += 'Y';
    out += of->name->name;
  } else {
    return written();
  }
  if (n.has_args)
    argsKey(n.args(), base, out, of->kind == DeclTreeKind::Class ? as<ClassTree>(of)->tmpl : nullptr);
}

void References::typeKey(const TypeTree *t, uint32_t base, std::string &out, unsigned quals, bool is_param) {
  const Underlying u = underlyingOf(t, base);
  if (!u.type)
    return;
  quals |= u.quals;
  // The qualifiers of an array are those of its elements, and a parameter that is one is a pointer.
  if (u.type->kind == TypeTreeKind::Array) {
    if (is_param) {
      out += '*';
    } else {
      out += '[';
      if (u.type->value)
        tokenKey(u.base + u.type->value->extent.first, u.base + u.type->value->extent.last, out);
      out += ']';
    }
    return typeKey(u.type->element, u.base, out, quals);
  }
  // As the types of functions have their parameters: without qualifiers, and a function is a pointer.
  if (is_param) {
    quals = 0;
    if (u.type->kind == TypeTreeKind::Function)
      out += '*';
  }
  if (quals)
    out += 'q' + std::to_string(quals) + ' ';
  if (u.alias_scope) {
    out += aliasedKey(u);
    return;
  }
  const size_t start = out.size();
  bareKey(*u.type, u.base, out);
  shorten(out, start);
}

// Without the qualifiers of `t` itself.
void References::bareKey(const TypeTree &t, uint32_t base, std::string &out) {
  auto written = [&] { tokenKey(base + t.extent.first, base + t.extent.last, out); };
  switch (t.kind) {
  case TypeTreeKind::Builtin:
    out += 'b' + std::to_string(int(t.builtin)) + ' ';
    return;
  case TypeTreeKind::Name:
    return nameKey(*t.name, base, out);
  case TypeTreeKind::Tag:
    if (t.decl->kind == DeclTreeKind::Class)
      return classKey(*as<ClassTree>(t.decl), out);
    return enumKey(*as<EnumTree>(t.decl), out);
  case TypeTreeKind::Pointer:
    out += '*';
    break;
  case TypeTreeKind::LValueReference:
    out += '&';
    break;
  case TypeTreeKind::RValueReference:
    out += "&&";
    break;
  case TypeTreeKind::MemberPointer:
    out += 'M';
    nameKey(*t.name, base, out);
    break;
  case TypeTreeKind::Function:
    paramsKey(*t.function, base, out);
    noexceptKey(*t.function, base, out);
    break;
  case TypeTreeKind::Atomic:
    out += 'A';
    break;
  case TypeTreeKind::Complex:
    out += 'C';
    break;
  default:
    return written();
  }
  typeKey(t.element, base, out);
}

void References::paramsKey(const FunctionTypeTree &f, uint32_t base, std::string &out) {
  out += '(';
  for (const ParamTree *p : f.params) {
    typeKey(p->type, base, out, 0, /*is_param=*/true);
    out += p->is_pack ? "...," : ",";
  }
  out += f.is_variadic ? "...)" : ")";
  if (f.quals || f.ref_qualifier)
    out += std::to_string(f.quals) + '&' + std::to_string(f.ref_qualifier);
  if (f.requires_clause)
    tokenKey(base + f.requires_clause->extent.first, base + f.requires_clause->extent.last, out);
}

// Part of a function type, but not of what overloads differ in.
void References::noexceptKey(const FunctionTypeTree &f, uint32_t base, std::string &out) {
  if (!f.has_noexcept)
    return;
  out += 'N';
  if (f.noexcept_value)
    tokenKey(base + f.noexcept_value->extent.first, base + f.noexcept_value->extent.last, out);
}

void References::headKey(const TemplateTree &t, std::string &out) {
  out += '<';
  for (const TemplateParamTree *p : t.params) {
    out += std::to_string(int(p->param_kind)) + (p->is_pack ? "..." : "");
    typeKey(p->type, p->base, out);
    if (p->constraint)
      nameKey(*p->constraint, p->base, out);
    out += ',';
  }
  out += '>';
  if (t.requires_clause)
    tokenKey(t.base + t.requires_clause->extent.first, t.base + t.requires_clause->extent.last, out);
}

// `d`: what `line` declares, with its template head.
std::string References::keyOf(const Declaration &line, const DeclTree &d) {
  const TemplateTree *const head = d.kind == DeclTreeKind::Template ? as<TemplateTree>(&d) : nullptr;
  const DeclTree &of = head && head->pattern ? *head->pattern : d;
  const Symbol *const symbol = of.symbol ? of.symbol : d.symbol;
  const Scope *scope = symbol ? symbol->scope : of.scope;
  const std::string name(line.name ? line.name->name : "");
  const bool is_specialization = specializations.contains(&of);
  // The parameters of the templates around, for what is read as tokens.
  param_names.clear();
  noteParams(head);
  noteParams(scope);

  std::string key;
  switch (line.kind) {
  case Declaration::Struct:
  case Declaration::Class:
  case Declaration::Union:
    classKey(*as<ClassTree>(&of), key);
    return key;
  case Declaration::Enum:
    enumKey(*as<EnumTree>(&of), key);
    return key;
  case Declaration::Parameter:
  case Declaration::TemplateTypeParameter:
  case Declaration::NonTypeTemplateParameter:
  case Declaration::TemplateTemplateParameter:
    placeKey(line.loc, key);
    return key + name;
  case Declaration::Enumerator: {
    const auto &e = *as<EnumeratorTree>(&of);
    const Scope *const around = e.of->symbol ? e.of->symbol->scope : e.of->scope;
    if (e.of->is_scoped) {
      enumKey(*e.of, key);
      key += "::";
    } else if (isLocal(around)) {
      placeKey(line.loc, key);
    } else {
      scopeKey(around, line.loc, key);
    }
    return key + 'V' + name;
  }
  default:
    break;
  }
  const bool is_function = of.kind == DeclTreeKind::Function;
  const bool is_variable = of.kind == DeclTreeKind::Variable;
  const Specifiers *const s = is_function   ? as<FunctionTree>(&of)->specifiers
                              : is_variable ? as<VariableTree>(&of)->specifiers
                                            : nullptr;
  const bool is_extern = s && s->storage == Storage::Extern;
  // A function, or an extern variable, that a block declares is that of the namespace around.
  if (scope && scope->kind == Scope::Block && (is_function || (is_variable && is_extern)))
    while (scope->parent && scope->kind != Scope::Namespace)
      scope = scope->parent;
  if (isLocal(scope)) {
    placeKey(line.loc, key);
    return key + name;
  }
  if ((is_function || is_variable) && isNamespaceScope(scope)) {
    const bool is_static = s && s->storage == Storage::Static;
    // In C++ a const variable is internal unless something says otherwise.
    bool is_const = false;
    if (is_variable && u.options.lang.isCXX() && !head && !is_extern && !(s && s->is_inline)) {
      Underlying t = underlyingOf(as<VariableTree>(&of)->type, of.base);
      unsigned quals = t.quals;
      while (t.type && t.type->kind == TypeTreeKind::Array) {
        t = underlyingOf(t.type->element, t.base);
        quals |= t.quals;
      }
      is_const = (s && s->is_constexpr) ||
                 (quals & unsigned(hir::QualType::Const) && !(quals & unsigned(hir::QualType::Volatile)));
    }
    // C and extern "C" have one entity for a name.
    if (!is_static && !is_const && (!u.options.lang.isCXX() || (s && s->is_extern_c)))
      return "c:" + name;
    if (is_static || is_const)
      fileKey(line.loc, key);
  }
  if (!specializedScopeKey(of, of.base, key))
    scopeKey(scope, line.loc, key);

  if (is_function) {
    const auto &f = *as<FunctionTree>(&of);
    const TypeTree *type = f.type;
    while (type && type->kind != TypeTreeKind::Function)
      type = type->element;
    key += 'F';
    // All constructors of a class have one name, and so do its destructor and conversion functions.
    key += f.function_kind == FunctionKind::Constructor  ? "{c}"
           : f.function_kind == FunctionKind::Destructor ? "{d}"
           : f.function_kind == FunctionKind::Conversion ? "{o}"
                                                         : name;
    if (is_specialization && head)
      argsKey(head->args, of.base, key);
    else if (head)
      headKey(*head, key);
    if (type) {
      // What decltype names of them is the same whatever they are called.
      for (size_t i = 0; i != type->function->params.size(); ++i)
        if (const Identifier *const param = type->function->params[i]->name)
          param_names.try_emplace(param, '%' + std::to_string(i) + ' ');
      paramsKey(*type->function, of.base, key);
      // Overloads of templates can differ in the result, and so can what a conversion converts to.
      if (head || f.function_kind == FunctionKind::Conversion)
        typeKey(f.function_kind == FunctionKind::Conversion && of.rare->converted ? of.rare->converted : type->element,
                of.base, key);
    }
    return key;
  }
  key += is_variable || of.kind == DeclTreeKind::Field || of.kind == DeclTreeKind::Binding ? 'V'
         : of.kind == DeclTreeKind::Typedef                                                ? 'Y'
         : of.kind == DeclTreeKind::Using                                                  ? 'U'
                                                                                           : 'Q';
  key += name;
  if (is_specialization && head)
    argsKey(head->args, of.base, key);
  // Using-declarations of one name can bring in overloads from several places.
  if (const NameTree *const target = of.kind == DeclTreeKind::Using ? as<UsingTree>(&of)->target : nullptr)
    tokenKey(of.base + target->extent.first, of.base + target->extent.last, key);
  return key;
}

void References::identify(const Declaration &line, const DeclTree &d) {
  if (line.loc != line.declared || ids.contains(line.declared))
    return;
  const std::string key = keyOf(line, d);
  ids.try_emplace(line.declared, hashOf(key));
}

void References::identifyNamespace(const Declaration &line, const Scope &around) {
  if (line.loc != line.declared || ids.contains(line.declared))
    return;
  std::string key;
  scopeKey(&around, line.loc, key);
  key += line.kind == Declaration::Namespace ? 'N' : 'M';
  if (line.name)
    key += line.name->name;
  else
    fileKey(line.loc, key);
  ids.try_emplace(line.declared, hashOf(key));
}
} // namespace lamvil::front
