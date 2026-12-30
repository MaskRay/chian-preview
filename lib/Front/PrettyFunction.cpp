//===- PrettyFunction.cpp - The text of __PRETTY_FUNCTION__ ---------------===//
#include "Front/Unit.h"

namespace lamvil::front {
// Types and names as clang prints them for programs, which look for "[T = type]" in the text.
class PrettyPrinter {
  Unit &u;
  // Of the template whose types are printed.
  TemplateParams params;
  // The source of its types and bounds that depend on parameters, by Type and by TemplateArg::text.
  std::unordered_map<const void *, std::string> written;

  std::string place(const char *what, SourceLoc loc) {
    const PresumedLoc at = u.diags.sources.presumed(loc);
    return "(" + std::string(what) + " at " + std::string(at.file) + ":" + std::to_string(at.line) + ":" +
           std::to_string(at.column) + ")";
  }
  std::string character(const TemplateArg &a);
  std::string scopeOf(const Decl &d);
  std::string withParams(const Function &f, const Type &t);
  std::string withDeclarator(QualType t, std::string inner);
  void noteWritten(QualType t, const TypeTree *tree, const Token *base);

public:
  explicit PrettyPrinter(Unit &u) : u(u) {}
  std::string type(QualType t) { return withDeclarator(t, ""); }
  // `shows_type`: the parameter has no type of its own that says what the number is.
  std::string arg(const TemplateArg &a, bool shows_type);
  bool isDefault(const Template &tmpl, std::span<const TemplateArg> args);
  std::string args(const Template &tmpl, std::span<const TemplateArg> args);
  std::string name(const Decl &d);
  std::string function(const Function &f);
};

static std::string qualifiersOf(unsigned quals) {
  std::string s;
  if (quals & QualType::Const)
    s += "const ";
  if (quals & QualType::Volatile)
    s += "volatile ";
  if (quals & QualType::Restrict)
    s += "__restrict ";
  return s;
}

std::string PrettyPrinter::character(const TemplateArg &a) {
  const TypeKind kind = a.type->kind;
  std::string s = kind == TypeKind::WChar    ? "L'"
                  : kind == TypeKind::Char8  ? "u8'"
                  : kind == TypeKind::Char16 ? "u'"
                  : kind == TypeKind::Char32 ? "U'"
                                             : "'";
  uint32_t c = uint32_t(a.value);
  if ((c & ~0xffu) == ~0xffu)
    c &= 0xff;
  static constexpr std::string_view escapes = "\\\\''\aa\bb\ff\nn\rr\tt\vv";
  char digits[16];
  for (size_t i = 0; i != escapes.size(); i += 2)
    if (c == uint8_t(escapes[i]))
      return s + "\\" + escapes[i + 1] + "'";
  if (c >= 32 && c < 127)
    return s + char(c) + "'";
  snprintf(digits, sizeof digits, c < 256 ? "\\x%02x" : c <= 0xffff ? "\\u%04x" : "\\U%08x", c);
  return s + digits + "'";
}

std::string PrettyPrinter::arg(const TemplateArg &a, bool shows_type) {
  switch (a.kind) {
  case TemplateArg::Type:
    return type(a.type);
  case TemplateArg::Integer: {
    const TypeKind kind = a.type->kind;
    if (a.type->isEnum()) {
      u.decls.complete(static_cast<EnumDecl &>(*a.type->enumeration));
      for (const EnumConstant *c : a.type->enumeration->constants)
        if (c->value == a.value)
          return name(*c);
    }
    if (a.type->isPointerLike() || a.type->isMemberPointer())
      return "nullptr";
    if (kind == TypeKind::Bool)
      return a.value ? "true" : "false";
    if (kind == TypeKind::Char || kind == TypeKind::WChar || kind == TypeKind::Char8 || kind == TypeKind::Char16 ||
        kind == TypeKind::Char32)
      return character(a);
    if (kind == TypeKind::SChar || kind == TypeKind::UChar)
      return (shows_type ? "(" + type(a.type) + ")" : "") + character(a);
    const std::string number =
        isSigned(a.type) ? std::to_string(int64_t(a.value)) : std::to_string(uint64_t(wrap(a.value, a.type)));
    if (!shows_type || kind == TypeKind::Int)
      return number;
    return kind == TypeKind::UInt        ? number + "U"
           : kind == TypeKind::Long      ? number + "L"
           : kind == TypeKind::ULong     ? number + "UL"
           : kind == TypeKind::LongLong  ? number + "LL"
           : kind == TypeKind::ULongLong ? number + "ULL"
                                         : "(" + type(a.type) + ")" + number;
  }
  case TemplateArg::Address:
    return (a.type->isReference() ? "" : "&") + (a.decl ? name(*a.decl) : std::string("nullptr"));
  case TemplateArg::Object:
    return type(a.type.unqualified()) + "{...}";
  case TemplateArg::Template:
    return name(*a.decl);
  case TemplateArg::Pack: {
    std::string s;
    for (const TemplateArg &e : a.elements())
      s += (s.empty() ? "" : ", ") + arg(e, shows_type);
    return "<" + s + ">";
  }
  case TemplateArg::Tokens:
    if (const auto it = written.find(a.text); it != written.end())
      return it->second;
    return a.param ? std::string(a.text->name) : "...";
  case TemplateArg::None:
    break;
  }
  return "(no value)";
}

// Whether the text has no parentheses, brackets, "typename" or "decltype".
static bool isSimple(const NameTree &n);
static bool isSimple(const ExprTree &e) {
  switch (e.kind) {
  case ExprKind::Number:
  case ExprKind::Character:
  case ExprKind::String:
  case ExprKind::Bool:
  case ExprKind::Nullptr:
    return true;
  case ExprKind::Name:
    return isSimple(*e.name);
  case ExprKind::Unary:
    return isSimple(*e.a);
  case ExprKind::Binary:
    return isSimple(*e.a) && isSimple(*e.b);
  default:
    return false;
  }
}
static bool isSimple(const TypeTree &t) {
  switch (t.kind) {
  case TypeTreeKind::Builtin:
    return true;
  case TypeTreeKind::Name:
    return isSimple(*t.name);
  case TypeTreeKind::Pointer:
  case TypeTreeKind::LValueReference:
  case TypeTreeKind::RValueReference:
  case TypeTreeKind::Qualified:
    return isSimple(*t.element);
  default:
    return false;
  }
}
static bool isSimple(const ArgTree &a) {
  return a.type ? isSimple(*a.type) : a.value ? isSimple(*a.value) : isSimple(*a.tmpl);
}
static bool isSimple(const NameTree &n) {
  return !n.is_typename && !n.scope_type() && !n.type() && (!n.scope() || isSimple(*n.scope())) &&
         std::ranges::all_of(n.args(), [](const ArgTree &a) { return isSimple(a); });
}

// Whether the last argument, which is written, is the same as the default one: where that depends on other parameters
// only for types with a simple form.
bool PrettyPrinter::isDefault(const Template &tmpl, std::span<const TemplateArg> args) {
  Tmpl &t = u.templates.templateOf(tmpl);
  const size_t last = args.size() - 1;
  const TemplateParam &param = tmpl.params[last];
  const TemplateParamTree *const tree = Templates::defaultOf(t, last);
  const ArgTree *const value = tree ? &tree->default_arg : nullptr;
  if (!value || param.is_pack || (param.kind == TemplateParam::Value && param.type->isPointerLike()))
    return false;
  const DepthMask mask = value->type ? value->type->mask : value->value ? value->value->mask : value->tmpl->mask;
  if ((mask & ~listsBelow(t.tree->depth)) && (param.kind == TemplateParam::Value || !isSimple(*value)))
    return false;
  Scratch scratch;
  Cx outer;
  outer.env = t.env, outer.state = &scratch.state, outer.errors = &u.loud;
  Attempt attempt(outer);
  std::vector<TemplateArg> all;
  return u.templates.complete(attempt.cx, t, args.first(last), all, tmpl.loc) && !attempt.failed() &&
         all[last] == args.back();
}

// Those of a type: without the ones that the default arguments give, and the elements of packs as arguments.
std::string PrettyPrinter::args(const Template &tmpl, std::span<const TemplateArg> args) {
  size_t count = args.size();
  while (count && count <= tmpl.params.size() && (args[count - 1].is_defaulted || isDefault(tmpl, args.first(count))))
    --count;
  std::string s;
  for (size_t i = 0; i != count; ++i) {
    const bool shows_type =
        i < tmpl.params.size() && tmpl.params[i].kind == TemplateParam::Value && tmpl.params[i].type->isAuto();
    const std::span<const TemplateArg> parts =
        args[i].kind == TemplateArg::Pack ? args[i].elements() : args.subspan(i, 1);
    for (const TemplateArg &a : parts)
      s += (s.empty() ? "" : ", ") + arg(a, shows_type);
  }
  return "<" + s + ">";
}

// What is in front of the name, with "::". Inline namespaces are left out.
std::string PrettyPrinter::scopeOf(const Decl &d) {
  const Function *f = d.kind == DeclKind::Record ? static_cast<const Record &>(d).function
                      : d.kind == DeclKind::Enum ? static_cast<const Enum &>(d).function
                                                 : nullptr;
  if (f)
    return withParams(*f, *f->type.operator->()) + "::";
  const DeclScope *s = d.scope;
  while (s && (!s->owner || s->kind == DeclScope::Template))
    s = s->parent;
  if (!s)
    return "";
  if (s->owner->kind == DeclKind::Namespace && s->owner->name &&
      static_cast<const NamespaceDecl *>(s->owner)->is_inline)
    return scopeOf(*s->owner);
  if (s->owner->kind == DeclKind::Enum && !static_cast<const Enum *>(s->owner)->is_scoped)
    return scopeOf(*s->owner);
  return name(*s->owner) + "::";
}

std::string PrettyPrinter::name(const Decl &d) {
  if (d.kind == DeclKind::Namespace && !d.name)
    return scopeOf(d) + "(anonymous namespace)";
  if (d.kind == DeclKind::Record) {
    const Record &r = static_cast<const Record &>(d);
    if (r.is_lambda)
      return place("lambda", r.loc);
    if (!r.name)
      return scopeOf(d) + place(r.is_union           ? "unnamed union"
                                : r.is_class_keyword ? "unnamed class"
                                                     : "unnamed struct",
                                r.loc);
    std::string s = scopeOf(d) + std::string(r.name->name);
    return r.instance && r.instance->from ? s + args(*r.instance->from, r.instance->args) : s;
  }
  if (d.kind == DeclKind::Enum && !d.name)
    return scopeOf(d) + place("unnamed enum", d.loc);
  if (d.kind == DeclKind::Function) {
    const Function &f = static_cast<const Function &>(d);
    if (f.parent && f.parent->is_lambda)
      return scopeOf(*f.parent) + "(lambda)::operator()";
    const std::string scope = scopeOf(d);
    if (f.function_kind == FunctionKind::Constructor || f.function_kind == FunctionKind::Destructor) {
      const char *tilde = f.function_kind == FunctionKind::Destructor ? "~" : "";
      return scope + tilde + (f.parent->name ? std::string(f.parent->name->name) : name(*f.parent));
    }
    if (f.function_kind == FunctionKind::Conversion)
      return scope + "operator " + type(f.type.element());
    return scope + std::string(f.name->name);
  }
  return scopeOf(d) + (d.name ? std::string(d.name->name) : "(unnamed)");
}

// `inner` is what stands in place of the name.
std::string PrettyPrinter::withDeclarator(QualType t, std::string inner) {
  auto with_name = [&](const std::string &base) {
    const std::string s = qualifiersOf(t.quals()) + base;
    return inner.empty() ? s : s + " " + inner;
  };
  if (const auto it = written.find(t.raw()); it != written.end())
    return with_name(it->second);
  switch (t->kind) {
  case TypeKind::Bool:
    return with_name("bool");
  case TypeKind::NullPtr:
    return with_name("std::nullptr_t");
  case TypeKind::Pointer:
  case TypeKind::LValueReference:
  case TypeKind::RValueReference:
  case TypeKind::MemberPointer: {
    const QualType to = t.element();
    std::string quals = qualifiersOf(t.quals());
    if (!quals.empty() && (inner.empty() || inner[0] == '(' || inner[0] == '['))
      quals.pop_back();
    inner = (t->isPointer()           ? "*"
             : t->isMemberPointer()   ? type(t->params[0]) + "::*"
             : t->isLValueReference() ? "&"
                                      : "&&") +
            quals + inner;
    if (to->isArray() || to->isFunction())
      inner = "(" + inner + ")";
    return withDeclarator(to, inner);
  }
  case TypeKind::Array: {
    // The first bracket follows the element at once.
    const bool is_first = inner.empty() || inner[0] == '[';
    const bool is_dependent = !t->args.empty() && t->args[0].kind == TemplateArg::Tokens;
    inner +=
        "[" +
        (is_dependent && t->args[0].param - 1 < params.size() ? std::string(params[t->args[0].param - 1].name->name)
         : is_dependent                                       ? arg(t->args[0], false)
         : t->is_unbounded || t->is_variable                  ? ""
                                                              : std::to_string(t->count)) +
        "]";
    const QualType element = t.element();
    return is_first && !element->isArray() && !element->isPointer() ? type(element) + inner
                                                                    : withDeclarator(element, inner);
  }
  case TypeKind::Function: {
    inner += "(";
    for (size_t i = 0; i != t->params.size(); ++i)
      inner += (i ? ", " : "") + type(t->params[i]);
    if (t->is_variadic)
      inner += t->params.empty() ? "..." : ", ...";
    inner += ")";
    if (t->method_quals)
      inner += " " + qualifiersOf(t->method_quals), inner.pop_back();
    if (t->ref_qualifier)
      inner += t->ref_qualifier == 1 ? " &" : " &&";
    if (t.isNoexcept())
      inner += " noexcept";
    return withDeclarator(t.element(), inner);
  }
  case TypeKind::Record:
  case TypeKind::Enum: {
    const Decl &d = t->isEnum() ? static_cast<const Decl &>(*t->enumeration) : *t->record;
    // One of a function has only its name.
    const bool is_local = t->isEnum() ? t->enumeration->function != nullptr : t->record->function != nullptr;
    return with_name(is_local && d.name ? std::string(d.name->name) : name(d));
  }
  case TypeKind::Vector:
    return with_name("__attribute__((__vector_size__(" + std::to_string(t->count) + " * sizeof(" + type(t.element()) +
                     ")))) " + type(t.element()));
  case TypeKind::TemplateParam:
    if (const uint32_t index = uint32_t(t->count); index < params.size() && params[index].name)
      return with_name(params[index].is_invented ? "auto" : std::string(params[index].name->name));
    return with_name("auto");
  case TypeKind::DependentTokens:
    return with_name("<dependent type>");
  case TypeKind::PackExpansion:
    return withDeclarator(t.element(), inner) + "...";
  default:
    if (std::string name = u.print(t.unqualified()); !name.empty())
      return with_name(name);
    return "";
  }
}

void PrettyPrinter::noteWritten(QualType t, const TypeTree *tree, const Token *base) {
  for (; tree && t; tree = tree->element) {
    if (tree->kind == TypeTreeKind::Name) {
      if (t->kind == TypeKind::TemplateId || t->kind == TypeKind::DependentName)
        written.emplace(t.raw(), (base[tree->extent.first - 1].is(Tok::Typename) ? "typename " : "") +
                                     textOf(base, tree->extent));
      return;
    }
    if (tree->kind == TypeTreeKind::Qualified)
      continue;
    if (tree->kind == TypeTreeKind::Array ? !t->isArray() : !t->isPointerLike())
      return;
    if (t->isArray() && !t->args.empty() && tree->value)
      written.emplace(t->args[0].text, textOf(base, tree->value->extent));
    t = t->element;
  }
}

std::string PrettyPrinter::withParams(const Function &f, const Type &t) {
  std::string s = name(f) + "(";
  for (size_t i = 0; i != t.params.size(); ++i)
    s += (i ? ", " : "") + type(t.params[i]);
  if (t.is_variadic)
    s += t.params.empty() ? "..." : ", ...";
  return s + ")";
}

std::string PrettyPrinter::function(const Function &f) {
  const Template *tmpl = f.instance && f.instance->from ? f.instance->from : nullptr;
  // The types as the template has them.
  const Type &t = tmpl && tmpl->function ? *tmpl->function->type.operator->() : *f.type.operator->();
  if (tmpl)
    params = tmpl->params;
  if (const FunctionTree *tree = tmpl && tmpl->function ? static_cast<const Fn *>(tmpl->function)->tree : nullptr;
      tree && tree->type && tree->type->kind == TypeTreeKind::Function) {
    noteWritten(t.element, tree->type->element, &u.tokens[tree->base]);
    for (size_t i = 0; i != std::min(t.params.size(), tree->type->function->params.size()); ++i)
      noteWritten(t.params[i], tree->type->function->params[i]->type, &u.tokens[tree->base]);
  }
  std::string s = withParams(f, t);
  if (t.method_quals)
    s += " " + qualifiersOf(t.method_quals), s.pop_back();
  if (t.ref_qualifier)
    s += t.ref_qualifier == 1 ? " &" : " &&";
  if (f.function_kind != FunctionKind::Constructor && f.function_kind != FunctionKind::Destructor)
    s = f.has_deduced_result ? "auto " + s : withDeclarator(t.element, s);
  if (f.is_virtual || (f.is_static_member && !f.hasExplicitObject()))
    s = (f.is_virtual ? "virtual " : "static ") + s;

  std::string values;
  auto add = [&](const Instance *instance, bool shows_type) {
    if (!instance || !instance->from || instance->is_explicit_specialization)
      return;
    const TemplateParams params = instance->from->params;
    // A class has the names of its definition.
    const TemplateTree *tree = static_cast<const Tmpl *>(instance->from)->tree;
    const TemplateTree *const definition = tree && !shows_type ? tree->definition : nullptr;
    for (size_t i = 0; i != std::min(params.size(), instance->args.size()); ++i) {
      const Identifier *name =
          definition && i < definition->params.size() ? definition->params[i]->name : params[i].name;
      if (name && !params[i].is_invented)
        values +=
            (values.empty() ? "" : ", ") + std::string(name->name) + " = " +
            arg(instance->args[i], shows_type || (params[i].kind == TemplateParam::Value && params[i].type->isAuto()));
    }
  };
  auto add_classes = [&](auto &self, const DeclScope *scope) -> void {
    if (!scope)
      return;
    self(self, scope->parent);
    if (scope->kind == DeclScope::Class)
      add(static_cast<const Record *>(scope->owner)->instance, false);
  };
  if (f.parent)
    add_classes(add_classes, f.scope);
  add(f.instance, true);
  return values.empty() ? s : s + " [" + values + "]";
}

std::string Builtins::prettyFunction(const Function &f) { return PrettyPrinter(u).function(f); }

std::string Builtins::plainName(const Function &f) {
  if (f.parent && f.parent->is_lambda)
    return "operator()";
  switch (f.function_kind) {
  case FunctionKind::Constructor:
  case FunctionKind::Destructor:
    return (f.function_kind == FunctionKind::Destructor ? "~" : "") +
           std::string(f.parent->name ? f.parent->name->name : "");
  case FunctionKind::Conversion:
    return "operator " + PrettyPrinter(u).type(f.type.element());
  default:
    return u.operators.nameOf(f);
  }
}
} // namespace lamvil::front
