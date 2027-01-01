//===- PrettyFunction.cpp - The text of __PRETTY_FUNCTION__ ---------------===//
#include "Front/Unit.h"

namespace lamvil::front {
// Types and names as clang prints them for programs, which look for "[T = type]" in the text.
class PrettyPrinter {
  Unit &u;
  const bool is_cxx;
  // Of the templates whose types are printed, by depth.
  std::vector<TemplateParams> params;
  // What the extents of the types' trees count from.
  const Token *tokens = nullptr;
  // The lists of parameters that stand for themselves in the types.
  DepthMask open_lists = 0;

  std::string place(const char *what, SourceLoc loc) {
    const PresumedLoc at = u.diags.sources.presumed(loc);
    return "(" + std::string(what) + " at " + remapPath(u.diags.sources.macro_prefixes, at.file) + ":" +
           std::to_string(at.line) + ":" + std::to_string(at.column) + ")";
  }
  std::string qualifiersOf(unsigned quals);
  std::string suffixOf(const Type &t);
  std::string character(const TemplateArg &a);
  // The value at `at` in the object of a template argument of class type, as clang prints it: "{1, &a.b}".
  std::string value(ConstantObject &o, QualType t, uint64_t at);
  std::string scopeOf(const Decl &d);
  // What the source says about the type; null if there is nothing. Sets `tokens`.
  const TypeTree *treeOf(const Fn &f);
  // `own`: `f`, or the function with open parameters that it is an instance of.
  std::string withParams(const Function &f, const Fn &own);
  std::string written(QualType t, const TypeTree &tree, std::string inner, unsigned quals = 0);
  std::string writtenParams(const Type &t, const FunctionTypeTree &tree);
  std::string withDeclarator(QualType t, std::string inner);
  void addParams(const Tmpl &t);
  // Null if it has none.
  const TemplateParam *param(uint64_t depth, uint64_t index) const {
    return depth < params.size() && index < params[depth].size() ? &params[depth][index] : nullptr;
  }

public:
  explicit PrettyPrinter(Unit &u) : u(u), is_cxx(u.options.lang.isCXX()) {}
  std::string type(QualType t) { return withDeclarator(t, ""); }
  // `is_short`: without namespaces, as clang names what is in the value of a class.
  std::string address(const TemplateArg &a, bool is_short = false);
  // `shows_type`: the parameter has no type of its own that says what the number is.
  std::string arg(const TemplateArg &a, bool shows_type);
  bool isDefault(const Template &tmpl, std::span<const TemplateArg> args);
  std::string args(const Template &tmpl, std::span<const TemplateArg> args);
  std::string name(const Decl &d);
  std::string function(const Function &f);
};

std::string PrettyPrinter::qualifiersOf(unsigned quals) {
  std::string s;
  if (quals & QualType::Const)
    s += "const ";
  if (quals & QualType::Volatile)
    s += "volatile ";
  if (quals & QualType::Restrict)
    s += is_cxx ? "__restrict " : "restrict ";
  return s;
}

// Behind the parameters of a function.
std::string PrettyPrinter::suffixOf(const Type &t) {
  std::string s = t.method_quals ? " " + qualifiersOf(t.method_quals) : "";
  if (!s.empty())
    s.pop_back();
  return s + (t.ref_qualifier == 1 ? " &" : t.ref_qualifier ? " &&" : "");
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

// Whether the types differ at most in qualifiers, which those of arrays have at the elements.
static bool isSameObject(QualType a, QualType b) {
  while (a->isArray() && b->isArray() && a->count == b->count)
    a = a.element(), b = b.element();
  return a->canonical == b->canonical;
}

// Whether an object of type `to` is at `at` in one of type `t`.
static bool hasObjectAt(QualType t, uint64_t at, QualType to) {
  if (!at && isSameObject(t, to))
    return true;
  if (t->isArray())
    return sizeOf(t.element()) && at < sizeOf(t) && hasObjectAt(t.element(), at % sizeOf(t.element()), to);
  if (!t->isRecord())
    return false;
  return std::ranges::any_of(t->record->fields,
                             [&](const Field *f) {
                               return !f->is_bit_field && at >= f->offset && at < f->offset + sizeOf(f->type) &&
                                      hasObjectAt(f->type, at - f->offset, to);
                             }) ||
         std::ranges::any_of(t->record->bases, [&](const BaseClass &b) {
           return at >= b.offset && hasObjectAt(b.record->type, at - b.offset, to);
         });
}

// The field of `r` or of its bases that has the byte at `at` in it, or with `is_end` the array that ends there. Of
// fields that overlap, such as those of a union and empty ones, the first with an object of type `to` there. Sets the
// class that declares it and where it starts.
static const Field *fieldAt(const Record &r, uint64_t at, QualType to, bool is_end, const Record *&in,
                            uint64_t &start) {
  const Field *found = nullptr;
  for (const Field *f : r.fields)
    if (!f->is_bit_field && at >= f->offset &&
        (is_end ? f->type->isArray() && at == f->offset + sizeOf(f->type) : at < f->offset + sizeOf(f->type)) &&
        (!found || (!hasObjectAt(found->type, at - found->offset, to) && hasObjectAt(f->type, at - f->offset, to))))
      found = f, in = &r, start = f->offset;
  for (size_t i = 0; !found && i != r.bases.size(); ++i)
    if (const BaseClass &b = r.bases[i]; at >= b.offset)
      if ((found = fieldAt(*b.record, at - b.offset, to, is_end, in, start)))
        start += b.offset;
  return found;
}

// Whether `r` has the base class `to` at `at`.
static bool hasBaseAt(const Record &r, uint64_t at, QualType to) {
  return std::ranges::any_of(r.bases, [&](const BaseClass &b) {
    return at >= b.offset && ((at == b.offset && b.record == to->record) || hasBaseAt(*b.record, at - b.offset, to));
  });
}

// The way from an object of type `t` to the one of type `to` that is `at` bytes behind its start, as ".a[2]". It ends
// at an object whose base class or, as void, whose start the address is.
static std::string designator(QualType t, uint64_t at, QualType to) {
  std::string path;
  while (at || !(isSameObject(t, to) || to->isVoid())) {
    // Behind the object itself.
    if (at == sizeOf(t) && isSameObject(t, to))
      break;
    if (t->isArray() && !isVariable(t) && sizeOf(t.element())) {
      const uint64_t size = sizeOf(t.element()), i = at / size;
      const bool is_end = i == t->count;
      path += "[" + std::to_string(i) + "]";
      at -= i * size, t = t.element();
      if (is_end)
        break;
      continue;
    }
    if (!t->isRecord())
      break;
    if (to->isRecord() && hasBaseAt(*t->record, at, to))
      return path;
    const Record *in = nullptr;
    uint64_t start = 0;
    const Field *field = fieldAt(*t->record, at, to, false, in, start);
    // Behind an array at its end.
    if (!field)
      field = fieldAt(*t->record, at, to, true, in, start);
    if (!field)
      break;
    at -= start;
    if (!field->is_anonymous)
      path += "." + (in != t->record ? std::string(in->name->name) + "::" : "") + std::string(field->name->name);
    t = field->type;
  }
  return at ? path + " + 1" : path;
}

// "name", or "Class::name" for a member.
static std::string shortName(const Decl &d) {
  const std::string own(d.name->name);
  return d.scope && d.scope->kind == DeclScope::Class ? std::string(as<Record>(d.scope->owner)->name->name) + "::" + own
                                                      : own;
}

// An address inside of a variable, or behind it. A pointer to the first element of an array has its name.
std::string PrettyPrinter::address(const TemplateArg &a, bool is_short) {
  const std::string entity = is_short ? shortName(*a.decl) : name(*a.decl);
  const bool is_reference = a.type->isReference();
  if (a.decl->kind != DeclKind::Variable || a.type->isMemberPointer())
    return (is_reference ? "" : "&") + entity;
  QualType t = a.decl->type;
  if (t->isReference())
    t = t.element();
  const QualType to = a.type.element();
  if (!is_reference && !a.value && t->isArray() && isSameObject(t.element(), to))
    return entity;
  const std::string path = designator(t, uint64_t(a.value), to);
  // As clang does: with a part, also a base class, which is not shown, the variable has no qualifiers.
  const bool is_whole = path.empty() && (to->isVoid() || isSameObject(t, to));
  return (is_reference ? "" : "&") + (is_whole || !a.decl->name ? entity : std::string(a.decl->name->name)) + path;
}

// The field of the class or of a base of it at the offset with this type, or null.
static const Field *fieldAt(const Record &r, uint64_t offset, QualType type) {
  for (const Field *f : r.fields)
    if (f->offset == offset && !f->is_bit_field && f->type->canonical == type->canonical)
      return f;
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual && b.offset <= offset)
      if (const Field *f = fieldAt(*b.record, offset - b.offset, type))
        return f;
  return nullptr;
}

std::string PrettyPrinter::value(ConstantObject &o, QualType t, uint64_t at) {
  std::string s;
  auto add = [&](const std::string &part) { s += (s.empty() ? "" : ", ") + part; };
  if (t->isArray()) {
    const QualType element = t.element();
    const uint64_t size = sizeOf(element);
    uint64_t n = size ? sizeOf(t) / size : 0;
    // The zeros at the end of a string are left out.
    const TypeKind kind = element->kind;
    const bool is_string = kind == TypeKind::Char || kind == TypeKind::SChar || kind == TypeKind::UChar ||
                           kind == TypeKind::WChar || kind == TypeKind::Char8 || kind == TypeKind::Char16 ||
                           kind == TypeKind::Char32;
    while (n && is_string &&
           std::all_of(o.bytes + at + (n - 1) * size, o.bytes + at + n * size, [](uint8_t c) { return !c; }))
      --n;
    for (uint64_t i = 0; i != n; ++i)
      add(value(o, element, at + i * size));
    return "{" + s + "}";
  }
  if (t->isRecord()) {
    const Record &r = *t->record;
    auto field = [&](const Field &f) {
      ConstantValue v;
      if (!f.is_bit_field)
        return value(o, f.type, at + f.offset);
      return u.constants.interpreter.readField(o, at, f, v) ? std::to_string(int64_t(v.bits)) : std::string("...");
    };
    if (r.is_union) {
      const Field *f = o.activeMember(at, r);
      if (!f && !r.fields.empty())
        f = r.fields.front();
      return f ? "{." + std::string(f->name ? f->name->name : "") + " = " + field(*f) + "}" : "{}";
    }
    for (const BaseClass &b : r.bases)
      add(value(o, b.record->type, at + b.offset));
    for (const Field *f : r.fields)
      if (f->name || !f->is_bit_field)
        add(field(*f));
    return "{" + s + "}";
  }
  const auto relocation = o.firstFrom(at);
  const bool has_address = relocation != o.relocations.end() && relocation->offset == at;
  // A reference member is named without "&", as address() does for its type.
  if (t->isPointer() || t->isReference() || t->isMemberPointer() || t->kind == TypeKind::NullPtr) {
    const Decl *d = has_address ? relocation->base->decl : nullptr;
    if (t->isMemberPointer()) {
      // A pointer to a data member is the offset, which the member is found by.
      if (!t.element()->isFunction()) {
        int64_t offset;
        memcpy(&offset, o.bytes + at, 8);
        if (offset >= 0)
          d = fieldAt(*t->params[0]->record, uint64_t(offset), t.element());
      }
      return d ? "&" + shortName(*d) : "0";
    }
    if (!has_address)
      return "nullptr";
    if (!d)
      return "...";
    int64_t offset;
    memcpy(&offset, o.bytes + at, 8);
    TemplateArg a;
    a.kind = TemplateArg::Address, a.decl = d, a.type = t, a.value = offset;
    return address(a, /*is_short=*/true);
  }
  if (t->isFloat()) {
    char text[64] = "...";
    if (const uint64_t size = sizeOf(t); size == sizeof(float) || size == sizeof(double)) {
      float f;
      double v;
      memcpy(&f, o.bytes + at, sizeof f);
      if (size == sizeof(double))
        memcpy(&v, o.bytes + at, sizeof v);
      else
        v = f;
      snprintf(text, sizeof text, "%e", v);
    }
    return text;
  }
  ConstantValue v;
  if (!u.constants.interpreter.read(o, at, t, v))
    return "...";
  const QualType integer = t->isEnum() ? underlying(t) : t;
  if (integer->kind == TypeKind::Bool)
    return v.bits ? "true" : "false";
  return isSigned(integer) ? std::to_string(int64_t(wrap(v.bits, integer)))
                           : std::to_string(uint64_t(wrap(v.bits, integer)));
}

std::string PrettyPrinter::arg(const TemplateArg &a, bool shows_type) {
  switch (a.kind) {
  case TemplateArg::Type:
    return type(a.type);
  case TemplateArg::Integer: {
    const TypeKind kind = a.type->kind;
    if (a.type->isEnum()) {
      u.decls.complete(as<EnumDecl>(*a.type->enumeration));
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
    return a.decl ? address(a) : "&nullptr";
  case TemplateArg::Object: {
    ConstantObject *const o =
        a.type->isRecord() ? u.constants.interpreter.constantVariable(as<Variable>(*a.decl)) : nullptr;
    return type(a.type.unqualified()) + (o ? value(*o, a.type, 0) : "{...}");
  }
  case TemplateArg::Template:
    return name(*a.decl);
  case TemplateArg::Pack: {
    std::string s;
    for (const TemplateArg &e : a.elements())
      s += (s.empty() ? "" : ", ") + arg(e, shows_type);
    return "<" + s + ">";
  }
  case TemplateArg::Tokens:
    // Its text is "T1_2" for the third one of the second list.
    if (a.param)
      if (const TemplateParam *p = param(strtoull(a.text->name.data() + 1, nullptr, 10), a.param - 1); p && p->name)
        return std::string(p->name->name);
    return a.param ? std::string(a.text->name) : "...";
  case TemplateArg::None:
  case TemplateArg::Invalid:
  case TemplateArg::Trees:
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
    return isSimple(*e.a());
  case ExprKind::Binary:
    return isSimple(*e.a()) && isSimple(*e.b());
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
  ArgList all;
  // Only up to the argument in question: its own default can be the wrong one to compute later ones from.
  return u.templates.complete(attempt.cx, t, args.first(last), all, tmpl.loc, last + 1) && !attempt.failed() &&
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
  const Function *f = d.kind == DeclKind::Record ? as<Record>(d).function
                      : d.kind == DeclKind::Enum ? as<Enum>(d).function
                                                 : nullptr;
  if (f) {
    // The caller can be in the middle of another signature.
    const DepthMask outer_lists = std::exchange(open_lists, 0);
    const Token *const outer_tokens = tokens;
    const std::string s = withParams(*f, as<Fn>(*f)) + "::";
    open_lists = outer_lists, tokens = outer_tokens;
    return s;
  }
  const DeclScope *s = d.scope;
  while (s && !s->owner)
    s = s->parent;
  if (!s)
    return "";
  if (s->owner->kind == DeclKind::Namespace && s->owner->name && as<NamespaceDecl>(s->owner)->is_inline)
    return scopeOf(*s->owner);
  if (s->owner->kind == DeclKind::Enum && !as<Enum>(s->owner)->is_scoped)
    return scopeOf(*s->owner);
  return name(*s->owner) + "::";
}

std::string PrettyPrinter::name(const Decl &d) {
  if (d.kind == DeclKind::Namespace && !d.name)
    return scopeOf(d) + "(anonymous namespace)";
  if (d.kind == DeclKind::Record) {
    const Record &r = as<Record>(d);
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
    const Function &f = as<Function>(d);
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
  switch (t->kind) {
  case TypeKind::Bool:
    return with_name(is_cxx || u.options.lang.standard >= LangOptions::C23 ? "bool" : "_Bool");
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
    inner += "[" +
             (is_dependent                        ? arg(t->args[0], false)
              : t->is_unbounded || t->is_variable ? ""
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
    else if (!is_cxx && t->has_prototype && t->params.empty())
      inner += "void";
    inner += ")";
    inner += suffixOf(*t.operator->());
    if (t.isNoexcept())
      inner += " noexcept";
    return withDeclarator(t.element(), inner);
  }
  case TypeKind::Record:
  case TypeKind::Enum: {
    const Decl &d = t->isEnum() ? static_cast<const Decl &>(*t->enumeration) : *t->record;
    if (!is_cxx)
      return with_name((t->isEnum()           ? "enum "
                        : t->record->is_union ? "union "
                                              : "struct ") +
                       (d.name ? std::string(d.name->name) : place("unnamed", d.loc)));
    // One of a function has only its name.
    const bool is_local = t->isEnum() ? t->enumeration->function != nullptr : t->record->function != nullptr;
    return with_name(is_local && d.name ? std::string(d.name->name) : name(d));
  }
  case TypeKind::Vector:
    return with_name("__attribute__((__vector_size__(" + std::to_string(t->count) + " * sizeof(" + type(t.element()) +
                     ")))) " + type(t.element()));
  case TypeKind::TemplateParam:
    if (const TemplateParam *p = param(t->count >> 32, uint32_t(t->count)); p && p->name)
      return with_name(p->is_invented ? "auto" : std::string(p->name->name));
    return with_name("auto");
  case TypeKind::TemplateId:
    return with_name(std::string(t->decl->name->name) + args(as<Template>(*t->decl), t->args));
  case TypeKind::DependentTokens:
    return with_name(unknown_type);
  case TypeKind::PackExpansion:
    return withDeclarator(t.element(), inner) + "...";
  default:
    if (std::string name = u.print(t.unqualified()); !name.empty())
      return with_name(name);
    return "";
  }
}

// `inner` as in withDeclarator. The names and qualifiers are those of the source, while the type tells what is no name
// there: a parameter with the type of an array or function is a pointer, and the name of a class template in itself
// has arguments.
std::string PrettyPrinter::written(QualType t, const TypeTree &tree, std::string inner, unsigned quals) {
  quals |= tree.quals;
  // Of an instance only the types are known.
  if (tree.mask & listsBelow(29) & ~open_lists && tree.kind != TypeTreeKind::Auto)
    return withDeclarator(t.with(quals), inner);
  const TypeTree *const element = tree.element;
  auto with_name = [&](std::string base) { return qualifiersOf(quals) + base + (inner.empty() ? "" : " " + inner); };
  auto name_of = [&](QualType named, const Extent &extent) {
    const std::string text = textOf(tokens, extent);
    if (const Instance *i = named->isRecord() ? named->record->instance : nullptr;
        i && i->from && named->record->name && text == named->record->name->name)
      return text + args(*i->from, i->args);
    if (named->kind == TypeKind::TemplateId && text == named->decl->name->name)
      return type(named.unqualified());
    return (extent.first && tokens[extent.first - 1].is(Tok::Typename) ? "typename " : "") + text;
  };
  auto auto_with = [&](const NameTree *constraint) {
    return (constraint ? textOf(tokens, constraint->extent) + " " : "") + "auto";
  };
  const bool is_decayed = t->isPointer();
  switch (tree.kind) {
  case TypeTreeKind::Name:
    if (is_decayed && tree.known && tree.known->isArray())
      return withDeclarator(t, inner);
    if (is_decayed && tree.known && tree.known->isFunction())
      return textOf(tokens, tree.extent) + " *" + inner;
    if (const DeclTree *param = tree.name->symbol ? tree.name->symbol->tree : nullptr;
        param && param->kind == DeclTreeKind::TemplateParam && as<TemplateParamTree>(param)->is_invented)
      return with_name(auto_with(as<TemplateParamTree>(param)->constraint));
    return with_name(name_of(t, tree.extent));
  case TypeTreeKind::Tag:
    // C: the definition can be there.
    if (!is_cxx)
      break;
    [[fallthrough]];
  case TypeTreeKind::Decltype:
  case TypeTreeKind::Transform:
    return with_name(textOf(tokens, tree.extent));
  case TypeTreeKind::Auto:
    // std::integral auto => integral auto, but not in a parameter.
    return with_name((tree.name ? textOf(tokens, {tree.name->extent.at, tree.name->extent.last}) + " " : "") +
                     (tree.builtin == TypeKind::DecltypeAuto ? "decltype(auto)" : "auto"));
  case TypeTreeKind::Qualified:
    if (tree.num_attributes)
      break;
    return written(t, *element, inner, quals);
  case TypeTreeKind::Pointer:
  case TypeTreeKind::LValueReference:
  case TypeTreeKind::RValueReference:
  case TypeTreeKind::MemberPointer: {
    if (!t.element() || t->isArray() || t->isFunction())
      break;
    std::string own = qualifiersOf(quals);
    if (!own.empty() && (inner.empty() || inner[0] == '(' || inner[0] == '['))
      own.pop_back();
    inner = (tree.kind == TypeTreeKind::Pointer           ? "*"
             : tree.kind == TypeTreeKind::MemberPointer   ? name_of(t->params[0], tree.name->extent) + "::*"
             : tree.kind == TypeTreeKind::LValueReference ? "&"
                                                          : "&&") +
            own + inner;
    if (element->kind == TypeTreeKind::Array || element->kind == TypeTreeKind::Function)
      inner = "(" + inner + ")";
    return written(t.element(), *element, inner);
  }
  case TypeTreeKind::Array:
    if (is_decayed) {
      const std::string own = qualifiersOf(tree.bracket_quals);
      inner = "*" + (inner.empty() ? own.substr(0, own.size() - !own.empty()) : own) + inner;
      if (element->kind == TypeTreeKind::Array)
        inner = "(" + inner + ")";
      return written(t.element(), *element, inner, quals);
    }
    if (!t->isArray())
      break;
    inner += "[" +
             (!t->args.empty() && tree.value      ? textOf(tokens, tree.value->extent)
              : t->is_unbounded || t->is_variable ? ""
                                                  : std::to_string(t->count)) +
             "]";
    if (const TypeTreeKind of = element->kind;
        inner[0] == '[' && of != TypeTreeKind::Array && of != TypeTreeKind::Pointer)
      return written(t.element(), *element, "", quals) + inner;
    return written(t.element(), *element, inner, quals);
  case TypeTreeKind::Function: {
    const QualType function = is_decayed ? t.element() : t;
    if (!function->isFunction() || tree.function->named)
      break;
    inner = (is_decayed ? "(*" + inner + ")" : inner) + writtenParams(*function.operator->(), *tree.function) +
            suffixOf(*function.operator->());
    if (function.isNoexcept())
      inner += " noexcept";
    return written(function.element(), *element, inner);
  }
  default:
    break;
  }
  return withDeclarator(t.with(quals), inner);
}

std::string PrettyPrinter::writtenParams(const Type &t, const FunctionTypeTree &tree) {
  std::string s = "(";
  for (size_t i = 0; i != t.params.size(); ++i) {
    const TypeTree *const param = i < tree.params.size() ? tree.params[i]->type : nullptr;
    const bool is_expansion = t.params[i]->kind == TypeKind::PackExpansion;
    const QualType own = is_expansion ? t.params[i].element() : t.params[i];
    s += (i ? ", " : "") + (param ? written(own, *param, "") : type(own)) + (is_expansion ? "..." : "");
  }
  if (t.is_variadic)
    s += t.params.empty() ? "..." : ", ...";
  else if (!is_cxx && t.has_prototype && t.params.empty())
    s += "void";
  return s + ")";
}

const TypeTree *PrettyPrinter::treeOf(const Fn &f) {
  const FunctionTree *tree = f.tree;
  // A definition elsewhere can have other names for the parameters of the templates around it.
  if (tree && tree->definition && !isInOpenClass(&f))
    tree = tree->definition;
  if (!tree || !tree->type || tree->type->kind != TypeTreeKind::Function || tree->type->function->named)
    return nullptr;
  tokens = &u.tokens[tree->base];
  return tree->type;
}

std::string PrettyPrinter::withParams(const Function &f, const Fn &own) {
  const std::string s = name(f);
  const Type &t = *own.type.operator->();
  const TypeTree *const tree = treeOf(own);
  return s + writtenParams(t, tree ? *tree->function : FunctionTypeTree());
}

void PrettyPrinter::addParams(const Tmpl &t) {
  const uint32_t depth = Templates::depthOf(t);
  if (params.size() <= depth)
    params.resize(depth + 1);
  params[depth] = t.params;
  open_lists |= listAt(depth);
}

std::string PrettyPrinter::function(const Function &f) {
  Tmpl *const tmpl = f.instance && f.instance->from ? &u.templates.templateOf(*f.instance->from) : nullptr;
  // The types as the templates around have them.
  Fn *own = as<Fn>(const_cast<Function *>(&f));
  const bool is_specialized = f.instance && f.instance->is_explicit_specialization;
  if (tmpl && tmpl->function && !is_specialized)
    own = as<Fn>(tmpl->function);
  if (own->tree && !is_specialized)
    if (const Encoding::OpenFunction open = u.encoding.openOf(*own, tmpl); open.function) {
      own = open.function;
      if (open.tmpl)
        addParams(*open.tmpl);
      for (const Class *o = open.around; o && o->is_open; o = Templates::classAround(o->scope))
        if (o->tmpl)
          addParams(*o->tmpl);
    }
  const Type &t = *own->type.operator->();
  std::string s = withParams(f, *own) + suffixOf(t);
  if (f.function_kind != FunctionKind::Constructor && f.function_kind != FunctionKind::Destructor) {
    const TypeTree *const tree = treeOf(*own);
    const TypeTree *const result = !tree                                         ? nullptr
                                   : f.function_kind == FunctionKind::Conversion ? own->tree->converted()
                                                                                 : tree->element;
    if (f.parent && f.parent->is_lambda)
      s = "auto " + s;
    else if (result && result->kind != TypeTreeKind::Decltype)
      s = written(t.element, *result, s);
    else
      s = f.has_deduced_result ? "auto " + s : withDeclarator(t.element, s);
  }
  if (f.is_virtual || (f.is_static_member && !f.hasExplicitObject()))
    s = (f.is_virtual ? "virtual " : "static ") + s;

  std::string values;
  auto add = [&](const Instance *instance, bool shows_type) {
    if (!instance || !instance->from || instance->is_explicit_specialization)
      return;
    const TemplateParams params = instance->from->params;
    // Those of the definition, as treeOf() has them.
    const TemplateTree *tree = as<Tmpl>(instance->from)->tree;
    const TemplateTree *const definition = tree && !(shows_type && isInOpenClass(own)) ? tree->definition : nullptr;
    for (size_t i = 0; i != std::min(params.size(), instance->args.size()); ++i) {
      const Identifier *name =
          definition && i < definition->params.size() ? definition->params[i]->name : params[i].name;
      std::string shown(name ? name->name : std::string_view());
      if (params[i].is_invented)
        shown = name ? shown + ":auto" : "auto:" + std::to_string(i + 1);
      if (!shown.empty())
        values +=
            (values.empty() ? "" : ", ") + shown + " = " +
            arg(instance->args[i], shows_type || (params[i].kind == TemplateParam::Value && params[i].type->isAuto()));
    }
  };
  auto add_classes = [&](auto &self, const DeclScope *scope) -> void {
    if (!scope)
      return;
    self(self, scope->parent);
    if (scope->kind == DeclScope::Class)
      add(as<Record>(scope->owner)->instance, false);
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
