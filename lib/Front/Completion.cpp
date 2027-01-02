//===- Completion.cpp - The names that fit at a cursor --------------------===//
#include "Front/Deduction.h"
#include "Front/Parser.h"
#include "Front/References.h"
#include "Front/Waiting.h"
#include "Lex/Preprocessor.h"
#include <algorithm>

namespace lamvil::front {
// Constructors, conversion functions and the like have names of their own.
static bool isWritten(const Identifier &id) { return !id.name.starts_with('{') && id.name != "operator type"; }

// Of a name that the entry gives to its declaration.
static hir::Declaration::Kind kindOf(const OutlineEntry &e, const Identifier *name) {
  using enum hir::Declaration::Kind;
  switch (e.shape) {
  case OutlineEntry::Class:
    return Class;
  case OutlineEntry::Enum:
    return name == e.name ? Enum : Enumerator;
  case OutlineEntry::Typedef:
  case OutlineEntry::Alias:
    return TypeAlias;
  case OutlineEntry::Function:
    return Function;
  case OutlineEntry::UsingName:
    return Using;
  default:
    return Variable;
  }
}

// What scopes declare, also in declarations that wait.
class Candidates {
  struct Entry {
    const Identifier *name;
    // Null if it waits, and for a macro.
    const Symbol *symbol;
    hir::Declaration::Kind kind;
    uint32_t level;
  };
  std::vector<Entry> entries;

  bool isWanted(const Unit &u, const Entry &e) const;

public:
  Wanted wanted = Wanted::All;
  // What is in front of the names of level 0, e.g. "A::", or empty.
  std::string qualifier;
  // Of the next scope. A name hides those with a larger one.
  uint32_t level = 0;

  // Members are read for what they are declared as, of which there are few compared with a namespace.
  void add(const Scope &s) {
    if (s.waiting && s.kind == Scope::Class)
      for (const Outline::Link &link : s.waiting->outline.links)
        s.find(link.name);
    for (const Symbol *newest : s.table)
      for (const Symbol *symbol = newest; symbol; symbol = symbol->prev)
        if (!symbol->is_hidden && symbol->name && isWritten(*symbol->name))
          entries.push_back({symbol->name, symbol, {}, level});
    if (s.waiting)
      for (const Outline::Link &link : s.waiting->outline.links)
        // "int A::f() {}" has the name A.
        if (const OutlineEntry &e = s.waiting->outline.entries[link.entry];
            isWritten(*link.name) && e.shape != OutlineEntry::MemberDefinition)
          entries.push_back({link.name, nullptr, kindOf(e, link.name), level});
  }
  // `s`: null if it is not known.
  void add(const Identifier &name, const Symbol *s) { entries.push_back({&name, s, hir::Declaration::Struct, level}); }
  // Adds the macros that are defined at the end of the file.
  void addMacros(const IdentifierTable &identifiers) {
    identifiers.forEach([&](const Identifier &id) {
      if (id.macro)
        entries.push_back({&id, nullptr, hir::Declaration::Macro, level});
    });
  }
  // Those that are no declarations in a scope.
  std::vector<hir::Completion> extra;
  // `deduced`: the type of a local variable.
  std::vector<hir::Completion> list(const Unit &u, const Scope *from, bool is_member,
                                    const std::function<QualType(Symbol &)> &deduced);
};

static QualType withoutReference(QualType t) { return t && t->isReference() ? t.element() : t; }

static std::string textOf(const Unit &u, uint32_t base, const Extent &extent) {
  std::string s;
  for (uint32_t i = extent.first; i <= extent.last; ++i) {
    const Token &t = u.tokens[base + i];
    s += s.empty() || !(t.flags & (Token::LeadingSpace | Token::StartOfLine)) ? "" : " ";
    s += isPunctuator(t.kind) ? spelling(t.kind) : textOf(t);
  }
  return s;
}

// The parameters as they are written.
static std::string textOf(const Unit &u, uint32_t base, std::span<ParamTree *const> params, bool is_variadic) {
  std::string s;
  for (const ParamTree *p : params)
    s += (s.empty() ? "" : ", ") + textOf(u, base, p->extent);
  return "(" + s + (!is_variadic ? ")" : s.empty() ? "...)" : ", ...)");
}

static std::string textOf(unsigned quals) {
  return std::string(quals & QualType::Const ? "const " : "") + (quals & QualType::Volatile ? "volatile " : "") +
         (quals & QualType::Restrict ? "__restrict " : "");
}

// The declaration of `name`, with names of types as they are written: "const size_type *name", "int (*name)(char c)".
// "" for an unnamed class or enumeration, and after an error.
static std::string declarationOf(const Unit &u, uint32_t base, const TypeTree &type, std::string name) {
  const TypeTree *const element = type.element;
  switch (type.kind) {
  case TypeTreeKind::Pointer:
  case TypeTreeKind::LValueReference:
  case TypeTreeKind::RValueReference:
  case TypeTreeKind::MemberPointer:
    name.insert(0, type.kind == TypeTreeKind::MemberPointer     ? textOf(u, base, type.name->extent) + "::*"
                   : type.kind == TypeTreeKind::Pointer         ? "*"
                   : type.kind == TypeTreeKind::LValueReference ? "&"
                                                                : "&&");
    if (element && (element->kind == TypeTreeKind::Array || element->kind == TypeTreeKind::Function))
      name = "(" + name + ")";
    break;
  case TypeTreeKind::Array:
    name += "[" + (type.value ? textOf(u, base, type.value->extent) : "") + "]";
    break;
  case TypeTreeKind::Function:
    name += textOf(u, base, type.function->params, type.function->is_variadic);
    name += type.function->quals & QualType::Const ? " const" : "";
    break;
  case TypeTreeKind::TypeofType:
    break;
  case TypeTreeKind::Qualified: {
    const bool is_pointer =
        element && (element->kind == TypeTreeKind::Pointer || element->kind == TypeTreeKind::MemberPointer);
    const std::string s =
        element ? declarationOf(u, base, *element, is_pointer ? textOf(type.quals) + name : name) : "";
    return s.empty() || is_pointer ? s : textOf(type.quals) + s;
  }
  default: {
    std::string s;
    if (type.kind == TypeTreeKind::Auto)
      s = type.builtin == TypeKind::DecltypeAuto ? "decltype(auto)" : "auto";
    else if (type.kind == TypeTreeKind::Builtin)
      s = hir::print(u.types.get(type.builtin), u.options.lang.isCXX());
    else if (type.kind != TypeTreeKind::Tag)
      s = textOf(u, base, type.extent);
    else if (type.decl->name)
      s = type.decl->name->name;
    else
      return "";
    return textOf(type.quals) + s + " " + name;
  }
  }
  return element ? declarationOf(u, base, *element, std::move(name)) : "";
}

// Whether the analysis knows more than the source says.
static bool isDeduced(const TypeTree &type) {
  const TypeTree *t = &type;
  while (t->element && t->kind != TypeTreeKind::Auto)
    t = t->element;
  // "auto" in a parameter is the name of a template parameter.
  const Symbol *const s = t->kind == TypeTreeKind::Name ? t->name->symbol : nullptr;
  return t->kind == TypeTreeKind::Auto || t->kind == TypeTreeKind::Decltype || t->kind == TypeTreeKind::Typeof ||
         (s && s->kind == SymbolKind::TypeParam && as<TemplateParamTree>(s->tree)->is_invented);
}

// Of an aggregate. An unnamed bit-field is none.
static bool isElement(const DeclTree &member) {
  return member.kind == DeclTreeKind::Field && (member.name || !as<VariableTree>(&member)->bit_width);
}

// "int f(int a, char b = 'x')", as the first declaration of the function has it, without specifiers. `tree` is null for
// an implicit function and a pointer to a function, `type` if it is not known.
static hir::Signature describe(const Unit &u, const Function *f, const FunctionTree *tree, QualType type,
                               const std::string &name) {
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
  if ((type ? type->method_quals : tree->type ? tree->type->function->quals : 0) & QualType::Const)
    s.text += " const";
  const FunctionKind kind = tree ? tree->function_kind : f ? f->function_kind : FunctionKind::Plain;
  if (kind == FunctionKind::Constructor || kind == FunctionKind::Destructor || kind == FunctionKind::Conversion)
    return s;
  const TypeTree *const result = tree && tree->type ? tree->type->element : nullptr;
  std::string whole = result && !(type && isDeduced(*result)) ? declarationOf(u, tree->base, *result, s.text) : "";
  if (whole.empty())
    whole = type ? hir::printDeclaration(type.element(), s.text, is_cxx) : "auto " + s.text;
  const size_t at = whole.find(s.text);
  for (auto &[first, last] : s.params)
    first += at, last += at;
  s.text = whole;
  return s;
}

// "S(Base, int first, char second)", for S{args}. A union has only its first member.
static hir::Signature describe(const Unit &u, const ClassTree &aggregate) {
  hir::Signature s{nullptr, (aggregate.name ? std::string(aggregate.name->name) : "") + "(", {}, false};
  auto add = [&](const std::string &element) {
    s.text += s.params.empty() ? "" : ", ";
    const uint32_t first = s.text.size();
    s.text += element;
    s.params.push_back({first, uint32_t(s.text.size())});
  };
  for (const BaseTree &b : aggregate.bases)
    add(textOf(u, aggregate.base, b.type->extent));
  for (const DeclTree *member : aggregate.members)
    if (isElement(*member) && !(aggregate.key == Tok::Union && s.params.size())) {
      const TypeTree &type = *as<ValueTree>(member)->type;
      const std::string name = member->name ? std::string(member->name->name) : "";
      const std::string declaration = declarationOf(u, member->base, type, name);
      // An anonymous union, or a type that is not simple.
      add(!declaration.empty() ? declaration : !name.empty() ? name : "{}");
    }
  s.text += ")";
  return s;
}

std::string describe(const Unit &u, const DeclTree &t, const Identifier *id) {
  const std::string name = id ? std::string(id->name) : "";
  const Decl *const d = t.symbol ? t.symbol->entity : nullptr;
  if (t.kind == DeclTreeKind::Function) {
    const Function *const f = d && d->kind == DeclKind::Function ? as<Function>(d) : nullptr;
    return describe(u, f, as<FunctionTree>(&t), f ? f->type : QualType(), name).text;
  }
  const TypeTree *type = nullptr;
  const void *variable = &t;
  if (t.kind == DeclTreeKind::Binding) {
    const auto &names = as<BindingTree>(&t)->names;
    variable = *std::ranges::find(names, id, &Symbol::name);
  } else if (t.kind == DeclTreeKind::Typedef) {
    type = as<TypedefTree>(&t)->type;
  } else if (ValueTree::isKind(t.kind)) {
    type = as<ValueTree>(&t)->type;
  } else {
    return "";
  }
  std::string s = type ? declarationOf(u, t.base, *type, name) : "";
  if (s.empty() || isDeduced(*type)) {
    const bool has_type =
        d && (d->kind == DeclKind::Variable || d->kind == DeclKind::Field || d->kind == DeclKind::Typedef);
    const QualType known = has_type ? d->type : u.references ? u.references->typeOfVariable(variable) : QualType();
    if (known)
      s = hir::printDeclaration(known, name, u.options.lang.isCXX());
  }
  return (t.kind == DeclTreeKind::Typedef && !s.empty() ? "typedef " : "") + s;
}

static hir::Completion describe(const Unit &u, const Symbol &symbol) {
  using enum hir::Declaration::Kind;
  const Symbol &s = *targetOf(const_cast<Symbol *>(&symbol));
  const DeclTree *const t = patternOf(s);
  const bool is_member = s.scope && s.scope->kind == Scope::Class;
  hir::Completion c{symbol.name, Variable, "", false, false};
  switch (t ? t->kind : DeclTreeKind::Using) {
  case DeclTreeKind::Function: {
    const auto &f = *as<FunctionTree>(t);
    c.kind = f.function_kind == FunctionKind::Destructor ? Destructor
             : !is_member                                ? Function
             : f.isStaticMember()                        ? StaticMethod
                                                         : Method;
    break;
  }
  case DeclTreeKind::Variable:
  case DeclTreeKind::Param:
  case DeclTreeKind::Field:
    c.kind = t->kind == DeclTreeKind::Param   ? Parameter
             : t->kind == DeclTreeKind::Field ? Field
             : is_member                      ? StaticMember
                                              : Variable;
    break;
  case DeclTreeKind::Class:
    c.kind = as<ClassTree>(t)->key == Tok::Union ? Union : as<ClassTree>(t)->key == Tok::Class ? Class : Struct;
    break;
  case DeclTreeKind::Enum:
    c.kind = Enum;
    break;
  case DeclTreeKind::Typedef:
    c.kind = TypeAlias;
    break;
  default:
    // Without a tree, e.g. what the compiler declares.
    c.kind = s.kind == SymbolKind::Namespace       ? Namespace
             : s.kind == SymbolKind::Class         ? Struct
             : s.kind == SymbolKind::Typedef       ? TypeAlias
             : s.kind == SymbolKind::Function      ? Function
             : s.kind == SymbolKind::Enumerator    ? Enumerator
             : s.kind == SymbolKind::TypeParam     ? TemplateTypeParameter
             : s.kind == SymbolKind::ValueParam    ? NonTypeTemplateParameter
             : s.kind == SymbolKind::TemplateParam ? TemplateTemplateParameter
             : s.kind == SymbolKind::Template      ? Concept
             : s.kind == SymbolKind::Using         ? Using
                                                   : Variable;
  }
  c.text = t && t->kind != DeclTreeKind::Typedef ? describe(u, *t, symbol.name) : "";
  return c;
}

bool Candidates::isWanted(const Unit &u, const Entry &e) const {
  using enum hir::Declaration::Kind;
  const hir::Declaration::Kind kind = e.symbol ? describe(u, *e.symbol).kind : e.kind;
  switch (wanted) {
  case Wanted::All:
    return true;
  case Wanted::Fields:
    return kind == Field;
  case Wanted::Locals:
    return (kind == Variable || kind == Parameter) && e.symbol && e.symbol->is_local;
  case Wanted::Tags:
    return kind == Struct || kind == Class || kind == Union || kind == Enum || kind == Namespace;
  case Wanted::Namespaces:
    return kind == Namespace || kind == NamespaceAlias;
  }
}

// `from`: the scope of the cursor. `is_member`: the levels are those of bases.
std::vector<hir::Completion> Candidates::list(const Unit &u, const Scope *from, bool is_member,
                                              const std::function<QualType(Symbol &)> &deduced) {
  if (wanted != Wanted::All)
    std::erase_if(entries, [&](const Entry &e) { return !isWanted(u, e); });
  std::ranges::stable_sort(entries, [](const Entry &a, const Entry &b) {
    const int order = a.name == b.name ? 0 : a.name->name.compare(b.name->name);
    return order ? order < 0 : a.level != b.level ? a.level < b.level : !a.symbol < !b.symbol;
  });
  std::vector<hir::Completion> out;
  for (size_t i = 0, end; i != entries.size(); i = end) {
    for (end = i + 1; end != entries.size() && entries[end].name == entries[i].name;)
      ++end;
    const size_t first = out.size();
    for (size_t j = i; j != end && entries[j].level == entries[i].level; ++j) {
      const Entry &e = entries[j];
      if (j != i && !(e.symbol && declaresFunction(*targetOf(const_cast<Symbol *>(e.symbol)))))
        continue;
      hir::Completion c = e.symbol ? describe(u, *e.symbol) : hir::Completion{e.name, e.kind, "", false, false};
      // "assert(expr)"
      if (const Macro *const m = c.kind == hir::Declaration::Macro ? e.name->macro : nullptr; m && m->is_function)
        c.text = std::string(e.name->name) + std::string(m->text, std::find(m->text, m->text_end, ')')) + ")";
      if (const DeclTree *const t = e.symbol && e.symbol->is_local ? e.symbol->tree : nullptr;
          t && (t->kind == DeclTreeKind::Binding || (ValueTree::isKind(t->kind) && isDeduced(*as<ValueTree>(t)->type))))
        if (const QualType type = deduced(const_cast<Symbol &>(*e.symbol)))
          c.text = hir::printDeclaration(type, std::string(e.name->name), u.options.lang.isCXX());
      if (!qualifier.empty() && !e.level)
        c.text = qualifier + std::string(c.name->name);
      // C: the name of `struct A` is "struct A".
      if (wanted == Wanted::Tags && c.name->name.starts_with("struct "))
        c.name = &u.identifiers.get(c.name->name.substr(7));
      c.is_inherited = is_member && e.level;
      if (e.symbol && e.symbol->access != Access::Public) {
        // Any class is taken for one that inherits a protected member.
        const Scope *s = from;
        while (s && s != e.symbol->scope && !(s->kind == Scope::Class && e.symbol->access == Access::Protected))
          s = s->parent;
        c.is_hidden = !s;
      }
      out.push_back(std::move(c));
    }
    // The newest was first.
    std::reverse(out.begin() + first, out.end());
  }
  return out;
}

// With those of inline namespaces and using-directives.
static void addNamespace(const Scope &s, Candidates &found, std::vector<const Scope *> &visited) {
  if (contains(visited, &s))
    return;
  visited.push_back(&s);
  found.add(s);
  for (const Nominated &n : s.nominated())
    addNamespace(*n.scope, found, visited);
}

void Parser::addMembers(Class &c, Candidates &found) {
  u.decls.complete(c);
  if (const ClassTree *const t = c.tree ? c.tree->definition : nullptr; t && t->inner)
    found.add(*t->inner);
  ++found.level;
  for (const hir::BaseClass &b : c.bases)
    addMembers(as<Class>(*b.record), found);
}

// Those of a class that depends on parameters, and of its bases as far as they can be guessed.
static void addLikelyMembers(References &guess, const ClassTree &c, Candidates &found) {
  // template <class... T> struct S : S<T>... {}
  std::vector<const ClassTree *> classes{&c};
  for (size_t i = 0; i != classes.size(); ++i) {
    if (classes[i]->inner)
      found.add(*classes[i]->inner);
    ++found.level;
    for (const BaseTree &b : classes[i]->bases)
      if (const ClassTree *const base = guess.likelyClassOf(*b.type); base && !contains(classes, base))
        classes.push_back(base);
  }
}

// `is_member`: behind "." or "->", or the name of a class and "::".
void Parser::complete(Candidates &found, bool is_member) {
  auto deduced = [&](Symbol &s) {
    TypeTree type;
    type.kind = TypeTreeKind::Decltype, type.value = exprTree(ExprKind::Name, t, t);
    type.value->name = nameOf(s, t), type.mask = type.value->mask = type.value->name->mask;
    type.extent = type.value->extent;
    return knownType(type);
  };
  std::vector<hir::Completion> all = found.list(u, scope, is_member, deduced);
  all.insert(all.end(), found.extra.begin(), found.extra.end());
  std::ranges::stable_sort(all, {}, [](const hir::Completion &c) { return c.name->name; });
  u.client.complete(all);
  u.has_completed = true;
  completeCall();
}

const ClassTree *Parser::likelyClassOf(const Constructed &c) {
  if (!c.known)
    return References(u).likelyClassOf(*c.type);
  const ClassTree *const tree = c.known->isRecord() ? as<Class>(*c.known->record).tree : nullptr;
  return tree ? tree->definition : nullptr;
}

// S{.
void Parser::completeDesignator(const Constructed &whole) {
  Candidates found;
  found.wanted = Wanted::Fields;
  if (const ClassTree *const c = whole ? likelyClassOf(whole) : nullptr; c && c->inner)
    found.add(*c->inner);
  complete(found, /*is_member=*/true);
}

// A() : a(1), name: the members and bases that are not in `inits`.
void Parser::completeInitialized(const ClassTree &c, std::span<const MemberInitTree> inits) {
  Candidates found;
  auto add = [&](const Identifier &name, const Symbol *s) {
    if (std::ranges::none_of(inits, [&](const MemberInitTree &m) { return m.name->id == &name; }))
      found.add(name, s);
  };
  for (const BaseTree &b : c.bases)
    if (b.type->kind == TypeTreeKind::Name && b.type->name->id)
      add(*b.type->name->id, b.type->name->symbol);
  for (const DeclTree *member : c.members)
    if (isElement(*member) && member->name)
      add(*member->name, member->symbol);
  complete(found, /*is_member=*/false);
}

// Of an array or aggregate: the type of what element `i` of a list in braces initializes, or null.
Parser::Constructed Parser::elementOf(const Constructed &whole, size_t i) {
  if (whole.known)
    if (const QualType element =
            whole.known->isArray() ? whole.known.element() : u.init.initializerListElement(whole.known))
      return Constructed(element);
  if (whole.type && whole.type->kind == TypeTreeKind::Array)
    return {whole.type->element, whole.base};
  const ClassTree *const c = likelyClassOf(whole);
  if (!c)
    return {};
  if (i < c->bases.size())
    return {c->bases[i].type, c->base};
  i -= c->bases.size();
  for (const DeclTree *member : c->members)
    if (isElement(*member) && !i--)
      return {as<ValueTree>(member)->type, member->base};
  return {};
}

// .points[1].x in a list for `whole`.
Parser::Constructed Parser::designatedBy(std::span<ExprTree *const> parts, Constructed whole) {
  for (const ExprTree *part : parts) {
    if (!whole)
      break;
    whole = part->b() ? elementOf(whole, 0) : fieldOf(likelyClassOf(whole), part->word);
  }
  return whole;
}

// By what the source says. Empty if it does not say what is called.
std::vector<const FunctionTree *> Parser::likelyFunctionsOf(const OpenCall &call) {
  References guess(u);
  return call.callee             ? guess.likelyFunctionsOf(*call.callee)
         : call.constructed.type ? guess.likelyConstructorsOf(*call.constructed.type)
                                 : std::vector<const FunctionTree *>();
}

// f(a, {b}), S{a, {b}}: the class or enumeration that argument `i` initializes, by the first function that has one.
Parser::Constructed Parser::parameterOf(const OpenCall &call, size_t i) {
  if (!call.callee && !call.constructed)
    return {};
  for (const hir::Signature &s : signaturesOf(call))
    if (const Function *const f = s.function) {
      const bool is_list = call.is_list && u.init.takesInitializerList(*f);
      if (!is_list && i >= f->type->params.size())
        continue;
      QualType type = withoutReference(f->type->params[is_list ? 0 : i]);
      type = is_list ? u.init.initializerListElement(type) : type;
      // Not S(const S &).
      if (type && (type->isRecord() || type->isEnum()) &&
          !(f->function_kind == FunctionKind::Constructor && type->record == f->parent))
        return Constructed(type);
    }
  if (const Constructed element = call.is_list ? elementOf(call.constructed, i) : Constructed())
    return element;
  // Shade s(a), t{a};
  if (!call.callee && !i && !likelyClassOf(call.constructed))
    return call.constructed;
  if (call.is_list)
    return {};
  for (const FunctionTree *f : likelyFunctionsOf(call))
    if (i < f->params.size() && References(u).likelyClassOf(*f->params[i]->type))
      return {f->params[i]->type, f->base};
  return {};
}

// left = {a}
Parser::Constructed Parser::assignedType(ExprTree &left) {
  TypeTree *const type = typeTree(TypeTreeKind::Decltype, t);
  ExprTree *const known = withKnownParts(left);
  type->value = known ? known : &left, type->mask = type->value->mask | (function ? UsesFrame : 0);
  return {type, base};
}

Parser::Constructed Parser::fieldOf(const ClassTree *c, const Identifier *name) {
  const Symbol *const s = c && c->inner ? c->inner->find(name) : nullptr;
  if (!s || !s->tree || s->tree->kind != DeclTreeKind::Field)
    return {};
  return {as<ValueTree>(s->tree)->type, s->tree->base};
}

// A() : name(x): the type of the member or base.
Parser::Constructed Parser::initializedType(NameTree &name, const Token *first, const FunctionTree &constructor) {
  const ClassTree *const c = constructor.owner ? constructor.owner->definition : nullptr;
  // Not name.symbol, which can be a parameter.
  if (const Constructed field = name.isQualified() ? Constructed() : fieldOf(c, name.id))
    return field;
  TypeTree *const type = typeTree(TypeTreeKind::Name, first);
  type->name = &name, type->mask = name.mask;
  return {type, base};
}

// Whether the first parameters of the function or template `d` can take `args`, which are Bad if they are not known.
static bool takesFirst(Unit &u, const Cx &cx, Decl &d, const Function &f, std::span<const TemplateArg> explicit_args,
                       std::span<const NodeId> args) {
  const std::span<const QualType> params = f.type.raw()->params.subspan(f.hasExplicitObject());
  std::optional<Deducer> deducer;
  if (d.kind == DeclKind::Template) {
    Tmpl &t = u.templates.templateOf(d);
    ArgList own;
    deducer.emplace(u, cx, t.params);
    if (!u.templates.expandArgs(cx, t, explicit_args, own) || !deducer->addExplicitArgs(explicit_args))
      return false;
  }
  for (size_t i = 0; i != std::min(args.size(), params.size()); ++i) {
    const QualType p = params[i];
    if (p->kind == TypeKind::PackExpansion)
      break;
    if (args[i] != Bad && !(p->is_dependent ? !deducer || deducer->matchOperand(p, args[i])
                                            : bool(u.overloading.conversionTo(cx, args[i], p))))
      return false;
  }
  return true;
}

// What the analysis finds for the call. Empty if it cannot know the functions, e.g. if they depend on parameters.
std::vector<hir::Signature> Parser::signaturesOf(const OpenCall &call) {
  std::vector<hir::Signature> signatures;
  Errors errors(u);
  Scratch scratch;
  Cx outline;
  outline.state = &scratch.state, outline.errors = &errors,
  outline.base = &tokens[call.constructed.type ? call.constructed.base : base];
  outline.ignores_access = true;
  const TypeTree *const written = call.constructed.type;
  const ExprTree *const callee_tree = call.callee ? withKnownParts(const_cast<ExprTree &>(*call.callee)) : nullptr;
  if ((call.callee && !callee_tree) || (written && written->mask & ~UsesFrame) ||
      (function && !u.decls.enterOutline(outline, *function)))
    return signatures;
  const UnevaluatedOperand operand(u.operators, outline);
  const Cx &cx = operand.cx;
  const SourceLoc loc = call.begin->loc;
  SmallVector<Decl *> found;
  QualType type, object;
  bool has_template_args = false;
  std::span<const TemplateArg> explicit_args;
  SmallVector<NodeId> args;
  // The type can be of another declaration.
  Cx of_args = cx;
  of_args.base = &tokens[base];
  for (ExprTree *arg : call.args) {
    const ExprTree *const known = withKnownParts(*arg);
    args.push_back(known ? u.exprs.check(of_args, *known) : Bad);
  }
  if (call.callee) {
    const NodeId callee = u.exprs.check(cx, *callee_tree);
    if (callee == Bad)
      return signatures;
    const Node n = cx.node(callee);
    if (n.is(NodeKind::OverloadSet)) {
      const Overloads o = u.overloads[uint32_t(n.b)];
      has_template_args = o.has_args;
      explicit_args = o.args;
      object = n.a == NodeId::None ? QualType() : cx.typeOf(n.a);
      u.overloading.collectOverloads(o.decls, found);
      if (o.name && !(found.size() && found[0]->scope && found[0]->scope->kind == DeclScope::Class)) {
        SmallVector<NodeId> known;
        std::ranges::copy_if(args, std::back_inserter(known), [](NodeId arg) { return arg != Bad; });
        SmallVector<Decl *> by_args;
        u.lookup.byArguments(cx, *o.name, known, by_args);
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
  } else if (const QualType whole = withoutReference(written ? u.type_trees.of(cx, *written) : call.constructed.known);
             whole && whole->isRecord() && u.nodes.requireComplete(cx, whole, loc)) {
    const Class &c = as<Class>(*whole->record);
    if (call.is_list && c.is_aggregate && c.tree)
      return {describe(u, *c.tree->definition)};
    u.init.constructorsOf(*whole->record, found);
  }
  // Of those that do not take the arguments, all are shown if there is no other.
  std::vector<hir::Signature> others;
  for (Decl *d : found) {
    const Function *const f = u.overloading.signatureOf(*d);
    if (!f)
      continue;
    const bool is_constructor = f->function_kind == FunctionKind::Constructor;
    // A const object only has its const members, and f<int>( only means templates.
    const bool has_object = f->parent && !is_constructor && !f->is_static_member && !f->hasExplicitObject();
    if ((has_template_args && d->kind != DeclKind::Template) ||
        (object && has_object && object.quals() & ~f->type->method_quals))
      continue;
    const std::string name = !is_constructor   ? u.operators.nameOf(*f)
                             : f->parent->name ? std::string(f->parent->name->name)
                                               : "";
    hir::Signature signature = describe(u, f, as<Fn>(f)->tree, f->type, name);
    // V{1, 2} for V(std::initializer_list<int>).
    const bool takes_list = call.is_list && u.init.takesInitializerList(*f);
    signature.takes_more |= takes_list;
    (takes_list || takesFirst(u, cx, *d, *f, explicit_args, args) ? signatures : others)
        .push_back(std::move(signature));
  }
  if (signatures.empty())
    signatures = std::move(others);
  if (type && type->isPointer())
    type = type.element();
  if (type && type->isFunction())
    signatures.push_back(describe(u, nullptr, nullptr, type, ""));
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
    const auto functions = likelyFunctionsOf(*call);
    for (const FunctionTree *f : functions) {
      const Scope *in = f->scope;
      // A constructor template is in the scope of its parameters.
      while (!call->callee && in->kind != Scope::Class)
        in = in->parent;
      const Identifier *const id = call->callee ? f->name : as<ClassTree>(in->owner)->name;
      signatures.push_back(describe(u, nullptr, f, {}, id ? std::string(id->name) : ""));
    }
    if (const ClassTree *const c = call->is_list ? likelyClassOf(call->constructed) : nullptr; c && functions.empty())
      signatures.push_back(describe(u, *c));
  }
  size_t num_args = call->args.size();
  if (const ClassTree *const c = call->field ? likelyClassOf(call->constructed) : nullptr) {
    num_args = c->bases.size();
    for (const DeclTree *member : c->members) {
      if (member->name == call->field)
        break;
      num_args += isElement(*member);
    }
  }
  std::erase_if(signatures,
                [&](const hir::Signature &s) { return num_args && num_args >= s.params.size() && !s.takes_more; });
  if (call->is_list)
    for (hir::Signature &s : signatures)
      s.text[s.text.find('(')] = '{', s.text.back() = '}';
  u.client.overloads(signatures, num_args);
}

// object.name()
ExprTree *Parser::memberCall(ExprTree &object, std::string_view name) {
  NameTree *const n = make<NameTree>(t, t);
  n->id = &u.identifiers.get(name), n->from = scope, n->order = u.num_orders;
  ExprTree *const callee = exprTree(ExprKind::Member, t, t, &object);
  callee->op = Tok::Dot, callee->name = n;
  return exprTree(ExprKind::Call, t, t, callee);
}

// *(type *)nullptr
ExprTree *Parser::valueOf(QualType type) {
  TypeTree *const pointer = typeTree(TypeTreeKind::Pointer, t);
  pointer->known = u.types.pointerTo(type);
  ExprTree *const cast = exprTree(ExprKind::Cast, t, t, exprTree(ExprKind::Nullptr, t, t));
  cast->type = pointer;
  ExprTree *const value = exprTree(ExprKind::Unary, t, t, cast);
  value->op = Tok::Star;
  return value;
}

// In a template: `e` with a value of the declared type in place of each part whose type depends on no parameter, such
// as this->items in this->items[0]. Null if the rest depends on one.
ExprTree *Parser::withKnownParts(ExprTree &e, unsigned depth) {
  auto is_open = [](DepthMask mask) { return bool(mask & ~UsesFrame); };
  if (!is_open(e.mask))
    return &e;
  // auto x = x;
  if (depth == 32)
    return nullptr;
  uint32_t type_base = base;
  if (const TypeTree *const type = References(u).declaredTypeOf(e, type_base);
      type && !is_open(type->mask) && (!type->mask || type_base == base) && !isDeduced(*type)) {
    const Restore<uint32_t> other_base(base, type_base);
    if (const QualType known = withoutReference(knownType(*type)); known && !known->isVoid())
      return valueOf(known);
  }
  if (e.kind == ExprKind::Name) {
    // auto &first = this->items[0];
    const Symbol *const s = e.name->symbol;
    DeclTree *const d = s && s->is_local ? s->tree : nullptr;
    // auto &[key, item] : this->named
    if (d && d->kind == DeclTreeKind::Binding && d->base == base && as<BindingTree>(d)->init.size() == 1) {
      auto &b = *as<BindingTree>(d);
      ExprTree *const init = withKnownParts(*b.init[0], depth + 1);
      if (!init)
        return nullptr;
      b.init = save(std::vector<ExprTree *>{init});
      ExprTree *const known = exprTree(ExprKind::Name, t, t);
      known->name = nameOf(const_cast<Symbol &>(*s), t), known->mask = known->name->mask = UsesFrame;
      return known;
    }
    if (!d || !ValueTree::isKind(d->kind) || d->base != base || as<ValueTree>(d)->init.size() != 1 ||
        !isDeduced(*as<ValueTree>(d)->type))
      return nullptr;
    return withKnownParts(*as<ValueTree>(d)->init[0], depth + 1);
  }
  const bool has_list = e.kind == ExprKind::Call || e.kind == ExprKind::Subscript;
  if (!has_list && e.kind != ExprKind::Member && e.kind != ExprKind::Paren && e.kind != ExprKind::Unary)
    return nullptr;
  ExprTree *const a = withKnownParts(*e.a(), depth + 1);
  if (!a || (e.kind == ExprKind::Member && is_open(e.name->mask)))
    return nullptr;
  ExprTree *const known = exprTree(e.kind, t, t, a);
  known->op = e.op, known->extent = e.extent, known->name = e.name;
  if (has_list) {
    std::vector<ExprTree *> list;
    // make_unique<Item>(args...) is as good without them.
    const bool has_types = a->kind == ExprKind::Name && a->name->has_args;
    for (ExprTree *arg : e.list()) {
      ExprTree *const value = withKnownParts(*arg, depth + 1);
      if (!value && (has_types || arg->kind == ExprKind::Expansion))
        continue;
      // {} converts to nearly every parameter.
      list.push_back(value ? value : exprTree(ExprKind::BracedList, t, t));
      known->mask |= list.back()->mask;
    }
    known->setList(save(list));
  }
  return known;
}

// Without a reference. Null if the analysis cannot know it.
QualType Parser::knownTypeOf(ExprTree &e) {
  TypeTree type;
  ExprTree *const known = withKnownParts(e);
  type.kind = TypeTreeKind::Decltype, type.value = known ? known : &e, type.extent = e.extent;
  // f() can be a call of a member function, which needs the class of *this.
  type.mask = type.value->mask | (function ? UsesFrame : 0);
  return withoutReference(knownType(type));
}

// E. or E->
void Parser::completeMember(const ExprTree &object, bool is_arrow) {
  auto *value = const_cast<ExprTree *>(&object);
  if (is_arrow) {
    // The operator-> of a class can return another class that has one.
    for (unsigned i = 0; i != 8; ++i) {
      const QualType known = knownTypeOf(*value);
      if (!known || !known->isRecord())
        break;
      value = memberCall(*value, "operator->");
    }
    ExprTree *const e = exprTree(ExprKind::Unary, t, t, value);
    e->op = Tok::Star;
    value = e;
  }
  const QualType known = knownTypeOf(*value);
  Candidates found;
  References guess(u);
  if (known && known->isRecord()) {
    addMembers(as<Class>(*known->record), found);
  } else if (object.kind == ExprKind::This) {
    const Scope *s = scope;
    while (s && !(s->kind == Scope::Class && !as<ClassTree>(s->owner)->is_lambda))
      s = s->parent;
    if (s)
      addLikelyMembers(guess, *as<ClassTree>(s->owner), found);
  } else if (const ClassTree *const c = known ? nullptr : guess.likelyClassOf(object, is_arrow)) {
    addLikelyMembers(guess, *c, found);
  } else if (!known) {
    addDemands(guess.demandsOf(object, is_arrow, ownClause()), found);
  }
  complete(found, /*is_member=*/true);
}

// "run(1, 2)", as a concept has it.
void Parser::addDemands(std::span<const References::Demand> demands, Candidates &found) {
  for (const References::Demand &d : demands) {
    std::string text(d.name->name);
    if (d.call) {
      const Extent &name = d.call->a()->name->extent;
      text = textOf(u, d.base, {name.at, d.call->extent.last, name.at});
    }
    found.extra.push_back(
        {d.name, d.call ? hir::Declaration::Method : hir::Declaration::Field, std::move(text), false, false});
  }
}

void Parser::addClass(const ClassTree &c, Class *instance, Candidates &found) {
  Scratch scratch;
  Errors errors(u);
  Cx cx;
  cx.state = &scratch.state, cx.errors = &errors;
  References guess(u);
  if (!instance && !c.is_templated)
    instance = u.lookup.classOfTree(cx, c);
  if (instance)
    addMembers(*instance, found);
  else
    addLikelyMembers(guess, c.definition ? *c.definition : c, found);
}

// A::name. `type`: A, if it is a type.
void Parser::completeIn(const ScopeRef &r, const TypeTree *type, Wanted wanted) {
  Candidates found;
  found.wanted = wanted;
  std::vector<const Scope *> visited;
  if (r.kind == ScopeRef::Namespace)
    addNamespace(*r.space, found, visited);
  else if (r.kind == ScopeRef::Instance)
    addMembers(*r.cls, found);
  else if (r.kind == ScopeRef::Enum && r.enumeration->definition && r.enumeration->definition->inner)
    found.add(*r.enumeration->definition->inner);
  else if (const ClassTree *const c = r.tree ? r.tree : type ? References(u).likelyClassOf(*type) : nullptr)
    addClass(*c, nullptr, found);
  else if (type)
    addDemands(References(u).demandsOf(*type, /*is_scope=*/true, ownClause()), found);
  complete(found, r.kind != ScopeRef::Namespace);
}

// What `scope` has to write in front of the names in `s`.
static std::string qualifierOf(const Scope *s, const Scope *scope) {
  std::string qualifier;
  for (; s; s = s->parent) {
    for (const Scope *p = scope; p; p = p->parent)
      if (p == s || p->real() == s)
        return qualifier;
    const Identifier *const name = s->owner                       ? s->owner->name
                                   : s->symbol() && !s->is_inline ? s->symbol()->name
                                                                  : nullptr;
    if (name && !(s->kind == Scope::Enum && !as<EnumTree>(s->owner)->is_scoped))
      qualifier = std::string(name->name) + "::" + qualifier;
  }
  return qualifier;
}

// Where a value of `type` is wanted: if it is an enumeration, its enumerators and all else.
void Parser::completeExpected(const Constructed &type) {
  if (u.has_completed || !type)
    return;
  QualType known = type.known;
  if (type.type) {
    const Restore<uint32_t> other_base(base, type.base);
    known = knownType(*type.type);
  }
  known = withoutReference(known);
  const DeclTree *const tree = known && known->isEnum() ? treeOf(*known->enumeration) : nullptr;
  if (tree && as<EnumTree>(tree)->definition)
    completeName(Wanted::All, as<EnumTree>(tree)->definition);
}

static bool isAccess(Tok t) { return t == Tok::Public || t == Tok::Protected || t == Tok::Private; }

// Where a declaration of a member can begin: the virtual functions of the bases that the class does not declare yet.
void Parser::addOverrides(Candidates &found) {
  const ClassTree *const c = scope->kind == Scope::Class ? as<ClassTree>(scope->owner) : nullptr;
  const Token *const before = u.cursor - 1;
  if (!c || !(before->is(Tok::LBrace) || before->is(Tok::RBrace) || before->is(Tok::Semi) || before->is(Tok::Virtual) ||
              (before->is(Tok::Colon) && isAccess(before[-1].kind))))
    return;
  struct Method {
    const Identifier *name;
    bool is_const;
    SmallVector<const Type *> params;
    bool operator==(const Method &) const = default;
  };
  auto canonical = [](QualType t) { return t ? t->canonical : nullptr; };
  std::vector<Method> methods;
  for (const Symbol *newest : scope->table)
    for (const Symbol *s = newest; s; s = s->prev)
      if (const DeclTree *const d = s->tree; d && d->kind == DeclTreeKind::Function && as<FunctionTree>(d)->type) {
        const auto &f = *as<FunctionTree>(d);
        Method m{s->name, bool(f.type->function->quals & QualType::Const), {}};
        for (const ParamTree *p : f.params)
          m.params.push_back(canonical(knownType(*p->type)));
        methods.push_back(std::move(m));
      }
  auto add = [&](auto &add, const Record &r) -> void {
    for (const Function *f : r.virtual_functions) {
      Method m{f->name, bool(f->type->method_quals & QualType::Const), {}};
      for (const QualType p : f->type->params)
        m.params.push_back(canonical(p));
      if (!f->name || !isWritten(*f->name) || f->function_kind == FunctionKind::Destructor || contains(methods, m))
        continue;
      methods.push_back(std::move(m));
      if (f->is_final)
        continue;
      // The names of an instance mean nothing here.
      const FunctionTree *const tree = as<Fn>(f)->tree;
      const std::string text =
          describe(u, f, tree && !tree->is_templated ? tree : nullptr, f->type, std::string(f->name->name)).text;
      found.extra.push_back({f->name, hir::Declaration::Method, text + " override", false, false});
    }
    for (const hir::BaseClass &b : r.bases)
      add(add, *b.record);
  };
  for (const BaseTree &b : c->bases)
    if (const QualType base = knownType(*b.type); base && base->isRecord()) {
      u.decls.complete(as<Class>(*base->record));
      add(add, *base->record);
    }
}

// A name without "::" in front of it. `expected`: the enumeration whose enumerators are also offered, or null.
void Parser::completeName(Wanted wanted, const EnumTree *expected) {
  createSymbolsOfParams();
  Candidates found;
  found.wanted = wanted;
  if (expected && expected->inner)
    found.qualifier = qualifierOf(expected->inner, scope);
  if (!found.qualifier.empty())
    found.add(*expected->inner), ++found.level;
  std::vector<const Scope *> visited;
  for (const Scope *s = scope; s; s = s->parent) {
    const Scope &in = s->real() ? *s->real() : *s;
    if (in.kind == Scope::Class && in.owner)
      addClass(*as<ClassTree>(in.owner), s->instance(), found);
    else
      addNamespace(in, found, visited);
    ++found.level;
  }
  if (wanted == Wanted::All) {
    addOverrides(found);
    found.addMacros(u.identifiers);
  }
  complete(found, /*is_member=*/false);
}

void Parser::completeMacros() {
  Candidates found;
  found.addMacros(u.identifiers);
  complete(found, /*is_member=*/false);
}

// for (auto &v : range) has no initializer: if the cursor is in the loop, v gets *range.begin(), or *range for an
// array.
void Parser::initializeElement(ExprTree *range, ShortSpan<ExprTree *const> &init, InitStyle &style) {
  const Token *const body = t + 1, *end = body;
  // if (x) a; else { b; }
  for (bool is_end = false; !is_end && !end->is(Tok::Eof);) {
    is_end = end->is(Tok::Semi) || end->is(Tok::LBrace);
    end = end->is(Tok::LParen) || end->is(Tok::LBrace) ? after(end) : end + 1;
    is_end &= !end->is(Tok::Else);
  }
  if (!at(Tok::RParen) || !u.hasCursor(body, end))
    return;
  init = save(std::vector<ExprTree *>{firstOf(*range)}), style = InitStyle::Copy;
}

ExprTree *Parser::firstOf(ExprTree &range) {
  const QualType known = knownTypeOf(range);
  ExprTree *const value =
      exprTree(ExprKind::Unary, t, t, known && known->isArray() ? &range : memberCall(range, "begin"));
  value->op = Tok::Star;
  return value;
}

// for_each(first, last, [](auto &x) {}) and for_each(range, [](auto &x) {}): a parameter most likely is an element.
void Parser::initializeParams(const FunctionTree &lambda) {
  if (!open_call || open_call->args.empty())
    return;
  ExprTree &first = *open_call->args[0];
  ExprTree *value = exprTree(ExprKind::Unary, t, t, &first);
  value->op = Tok::Star;
  if (!knownTypeOf(*value))
    value = firstOf(first);
  for (ParamTree *p : lambda.params)
    if (p->type && !p->is_pack && p->init.empty() && isDeduced(*p->type))
      p->init = save(std::vector<ExprTree *>{value}), p->style = InitStyle::Copy;
}
} // namespace lamvil::front
