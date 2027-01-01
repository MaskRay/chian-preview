//===- Mangle.cpp - Names in the object file ------------------------------===//
#include "HIR/Mangle.h"
#include "HIR/Evaluate.h"
#include "HIR/HIR.h"
#include "HIR/Interpreter.h"
#include "HIR/Layout.h"
#include <algorithm>
#include <cstring>
#include <set>

namespace lamvil::hir {
// The class whose member the function seems to be in names although it is a friend, or null.
static const Record *friendOf(const Decl &d) {
  if (d.kind == DeclKind::Template)
    return as<Template>(d).friend_of;
  if (d.kind != DeclKind::Function)
    return nullptr;
  const Function &f = as<Function>(d);
  return f.instance && f.instance->from ? f.instance->from->friend_of : f.rare->friend_of;
}

// The namespace, class or enumeration that `d` is a member of; null: the global namespace.
static const Decl *scopeOf(const Decl &d) {
  if (const Record *r = friendOf(d))
    return r;
  return d.scope ? d.scope->owner : nullptr;
}

const Function *functionAround(const Decl &d) {
  switch (d.kind) {
  case DeclKind::Record:
    return as<Record>(d).function;
  case DeclKind::Enum:
    return as<Enum>(d).function;
  case DeclKind::Variable:
    return as<Variable>(d).linkage == Linkage::None ? as<Variable>(d).function : nullptr;
  default:
    return nullptr;
  }
}

// The variable or field whose initializer has the lambda.
static const Decl *initializedBy(const Decl &d) {
  if (d.kind != DeclKind::Record || !as<Record>(d).is_lambda || functionAround(d))
    return nullptr;
  return as<Record>(d).context;
}

// The parameter whose default argument has the lambda.
static const Variable *defaultArgumentWith(const Decl &d) {
  if (d.kind != DeclKind::Record || !as<Record>(d).is_lambda || !functionAround(d))
    return nullptr;
  return as<Variable>(as<Record>(d).context);
}

static bool isStd(const Decl *d) {
  return d && d->kind == DeclKind::Namespace && d->name && d->name->name == "std" && !scopeOf(*d);
}

bool isStdByte(const Enum &e) { return e.name && e.name->name == "byte" && isStd(scopeOf(e)); }

static const Instance *instanceOf(const Decl &d) {
  switch (d.kind) {
  case DeclKind::Record:
    return as<Record>(d).instance;
  case DeclKind::Function:
    // __invoke and the conversion of a generic lambda have the arguments of its operator.
    if (const Function *link = as<Function>(d).lambda_link())
      for (const Function *f : {link, static_cast<const Function *>(link->lambda_link())})
        if (f->instance)
          return f->instance;
    [[fallthrough]];
  case DeclKind::Variable:
    return as<Entity>(d).instance;
  default:
    return nullptr;
  }
}

bool hasExternalName(QualType t) {
  if (t->isRecord())
    return hasExternalName(*t->record);
  if (t->isEnum())
    return hasExternalName(*t->enumeration);
  auto find = [&] {
    return std::ranges::all_of(t->params, [](QualType p) { return hasExternalName(p); }) &&
           (!t.element() || hasExternalName(t.element()));
  };
  if (!t->isFunction())
    return find();
  // As a class from a template, it can have a very long way to its ends.
  if (t->name_reach == NameReach::Unknown)
    t->name_reach = find() ? NameReach::Program : NameReach::File;
  return t->name_reach == NameReach::Program;
}

static bool isExternalArg(const TemplateArg &a) {
  if (a.kind == TemplateArg::Pack)
    return std::all_of(a.pack, a.pack + a.count, isExternalArg);
  if (a.kind == TemplateArg::Address && a.decl)
    return hasExternalName(*a.decl);
  if (a.kind == TemplateArg::Object)
    return as<Variable>(a.decl)->linkage == Linkage::External;
  // The type of an integer does not count.
  return a.kind == TemplateArg::Integer || !a.type || a.type->is_dependent || hasExternalName(a.type);
}

static bool findExternalName(const Decl &d, bool checks_type = true) {
  if (d.kind == DeclKind::Namespace && as<NamespaceDecl>(d).is_internal)
    return false;
  if (d.kind == DeclKind::Function || d.kind == DeclKind::Variable)
    if (as<Entity>(d).linkage == Linkage::Internal)
      return false;
  if (const Instance *i = instanceOf(d))
    for (const TemplateArg &a : i->args)
      if (!isExternalArg(a))
        return false;
  // Another file cannot name the type. One that is deduced does not count.
  if (checks_type && (d.kind == DeclKind::Variable ? !functionAround(d) : d.kind == DeclKind::Function) &&
      !as<Entity>(d).is_extern_c) {
    const QualType t = as<Entity>(d).type;
    if (d.kind == DeclKind::Function && as<Function>(d).has_deduced_result
            ? !std::ranges::all_of(t->params, [](QualType p) { return hasExternalName(p); })
            : !hasExternalName(t))
      return false;
  }
  // Its linkage is that of an attribute.
  if (d.kind == DeclKind::Record && as<Record>(d).linkage == Linkage::Internal && !as<Record>(d).is_lambda &&
      !functionAround(d))
    return false;
  if (const Function *f = functionAround(d))
    return hasExternalName(*f) && (f->is_linkonce || f->is_inline || defaultArgumentWith(d));
  if (d.kind == DeclKind::Record && as<Record>(d).is_lambda) {
    const Decl *context = initializedBy(d);
    // The variable can have the type of the lambda itself.
    return context && findExternalName(*context, /*checks_type=*/false);
  }
  const Decl *scope = scopeOf(d);
  // One without a name has a number in a class.
  if ((d.kind == DeclKind::Record || d.kind == DeclKind::Enum) && !d.name &&
      !(scope && scope->kind == DeclKind::Record))
    return false;
  return !scope || hasExternalName(*scope);
}

// Classes from templates know it: the arguments of one can be a very long way.
bool hasExternalName(const Decl &d) {
  if (d.kind != DeclKind::Record || !as<Record>(d).instance)
    return findExternalName(d);
  const Record &r = as<Record>(d);
  if (r.name_reach == NameReach::Unknown)
    r.name_reach = findExternalName(d) ? NameReach::Program : NameReach::File;
  return r.name_reach == NameReach::Program;
}

// In the caches of types and records.
static constexpr uint8_t LimitsAreKnown = 8;

uint8_t visibilityLimits(QualType t) {
  if (t->isRecord())
    return visibilityLimits(*t->record);
  if (t->isEnum())
    return visibilityLimits(*t->enumeration);
  if (t->isFunction() && t->visibility_limits)
    return t->visibility_limits & ~LimitsAreKnown;
  uint8_t limits = t.element() ? visibilityLimits(t.element()) : 0;
  for (const QualType p : t->params)
    limits |= visibilityLimits(p);
  if (t->isFunction())
    t->visibility_limits = limits | LimitsAreKnown;
  return limits;
}

static uint8_t findVisibilityLimits(const Decl &d, bool is_type);

static uint8_t limitsOf(std::span<const TemplateArg> args, bool is_type) {
  uint8_t limits = 0;
  for (const TemplateArg &a : args) {
    if (a.kind == TemplateArg::Pack)
      limits |= limitsOf({a.pack, a.count}, is_type);
    else if (a.kind == TemplateArg::Address && a.decl)
      limits |= visibilityLimits(*a.decl);
    else if (a.kind == TemplateArg::Template && a.decl)
      limits |= findVisibilityLimits(*a.decl, is_type);
    else if (a.kind == TemplateArg::Type || a.kind == TemplateArg::Object)
      limits |= visibilityLimits(a.type);
  }
  return limits;
}

static const Record *classAround(const Decl &d) {
  return d.scope && d.scope->owner && d.scope->owner->kind == DeclKind::Record ? as<Record>(d.scope->owner) : nullptr;
}

static Visibilities givenVisibility(const Decl &d) {
  switch (d.kind) {
  case DeclKind::Record:
    return as<Record>(d).visibility;
  case DeclKind::Enum:
    return as<Enum>(d).visibility;
  case DeclKind::Template:
    return as<Template>(d).visibility;
  case DeclKind::Function:
  case DeclKind::Variable:
    return {as<Entity>(d).attrs.visibility, 0};
  default:
    return {};
  }
}

// Those by the parameters and arguments of the templates that `d` is from.
static uint8_t limitsByArguments(const Decl &d, bool is_type) {
  uint8_t limits = 0;
  if (const Instance *const i = instanceOf(d)) {
    if (is_type ? i->has_type_visibility : i->has_visibility)
      return 0;
    limits = limitsOf(i->args, is_type);
    if (i->from)
      for (const TemplateParam &p : i->from->params)
        if (p.kind == TemplateParam::Value && p.type)
          limits |= visibilityLimits(p.type);
  }
  const Record *const outer = classAround(d);
  // What is declared in an explicit specialization has nothing to do with the template.
  if (outer && !(outer->instance && outer->instance->is_explicit_specialization))
    limits |= limitsByArguments(*outer, is_type);
  return limits;
}

static uint8_t limitsOfClass(const Record &r, bool is_type);

// `is_type`: those of a type itself and not of its members.
static uint8_t findVisibilityLimits(const Decl &d, bool is_type) {
  const uint8_t limits = limitsByArguments(d, is_type);
  const Visibilities visibility = givenVisibility(d);
  if (const uint8_t given = is_type ? visibility.type : visibility.symbols)
    return limits | (given == 1 ? 0 : given == 4 ? LimitedToProtected : LimitedToHidden);
  if (const Function *const f = functionAround(d))
    return limits | visibilityLimits(*f);
  const Record *const outer = classAround(d);
  const uint8_t around = outer ? limitsOfClass(*outer, is_type) : uint8_t(LimitedByOption);
  if (d.kind != DeclKind::Variable || !(around & LimitedByOption) || as<Variable>(d).is_extern_c)
    return limits | around;
  return limits | around | visibilityLimits(as<Variable>(d).type);
}

static uint8_t limitsOfClass(const Record &r, bool is_type) {
  uint8_t &limits = is_type ? r.visibility_limits : r.member_limits;
  if (!limits)
    limits = findVisibilityLimits(r, is_type) | LimitsAreKnown;
  return limits & ~LimitsAreKnown;
}

uint8_t visibilityLimits(const Decl &d) {
  if (d.kind == DeclKind::Record)
    return limitsOfClass(as<Record>(d), /*is_type=*/true);
  return findVisibilityLimits(d, /*is_type=*/d.kind == DeclKind::Enum);
}

std::string_view operatorCode(Tok op, bool is_unary, bool is_array) {
  switch (op) {
  case Tok::New:
    return is_array ? "na" : "nw";
  case Tok::Delete:
    return is_array ? "da" : "dl";
  case Tok::CoAwait:
    return "aw";
  case Tok::Plus:
    return is_unary ? "ps" : "pl";
  case Tok::Minus:
    return is_unary ? "ng" : "mi";
  case Tok::Amp:
    return is_unary ? "ad" : "an";
  case Tok::Star:
    return is_unary ? "de" : "ml";
  case Tok::Tilde:
    return "co";
  case Tok::Slash:
    return "dv";
  case Tok::Percent:
    return "rm";
  case Tok::Pipe:
    return "or";
  case Tok::Caret:
    return "eo";
  case Tok::Equal:
    return "aS";
  case Tok::PlusEqual:
    return "pL";
  case Tok::MinusEqual:
    return "mI";
  case Tok::StarEqual:
    return "mL";
  case Tok::SlashEqual:
    return "dV";
  case Tok::PercentEqual:
    return "rM";
  case Tok::AmpEqual:
    return "aN";
  case Tok::PipeEqual:
    return "oR";
  case Tok::CaretEqual:
    return "eO";
  case Tok::LessLess:
    return "ls";
  case Tok::GreaterGreater:
    return "rs";
  case Tok::LessLessEqual:
    return "lS";
  case Tok::GreaterGreaterEqual:
    return "rS";
  case Tok::EqualEqual:
    return "eq";
  case Tok::ExclaimEqual:
    return "ne";
  case Tok::Less:
    return "lt";
  case Tok::Greater:
    return "gt";
  case Tok::LessEqual:
    return "le";
  case Tok::GreaterEqual:
    return "ge";
  case Tok::Spaceship:
    return "ss";
  case Tok::Exclaim:
    return "nt";
  case Tok::AmpAmp:
    return "aa";
  case Tok::PipePipe:
    return "oo";
  case Tok::PlusPlus:
    return "pp";
  case Tok::MinusMinus:
    return "mm";
  case Tok::Comma:
    return "cm";
  case Tok::ArrowStar:
    return "pm";
  case Tok::Arrow:
    return "pt";
  case Tok::LParen:
    return "cl";
  case Tok::LBracket:
    return "ix";
  case Tok::Question:
    return "qu";
  default:
    return "?";
  }
}

// As for 32-bit Arm: macOS does not use the names of the AAPCS64.
static std::string neonName(const Type &vector) {
  const QualType element = vector.element;
  const std::string bits = std::to_string(8 * sizeOf(element));
  const char *const kind = vector.neon == NeonKind::Poly         ? "poly"
                           : element->kind == TypeKind::BFloat16 ? "bfloat"
                           : element->kind == TypeKind::MFloat8  ? "mfloat"
                           : element->isFloat()                  ? "float"
                           : isSigned(element)                   ? "int"
                                                                 : "uint";
  return (vector.count * sizeOf(element) == 8 ? "__simd64_" : "__simd128_") + (kind + bits) + "_t";
}

namespace {
class Mangler {
  struct Key {
    const void *object;
    unsigned quals;
    bool operator==(const Key &) const = default;
  };
  std::vector<Key> substitutions;
  // The tags that the name has.
  std::set<std::string_view> tags;
  // Whether parameters show which list they are in.
  bool shows_lists = false;
  // The number of lists around the one that is written.
  uint32_t num_outer_lists = 0;
  // The next type is that of an array in the argument of a template, whose elements have no qualifiers.
  bool drops_quals = false;
  // The function types around what is written, and whether it is in the result of the innermost one, or behind its
  // parameters.
  int function_depth = 0;
  bool is_in_result = false;
  // Of the constraints that are written.
  const Template *around = nullptr;
  // Its attributes have the tags of its type, too.
  const Entity *tagged = nullptr;
  // Apple clang has the names of clang 6 (-fclang-abi-compat=6): without constraints and declarations of parameters,
  // and with other substitutions.
  const bool is_apple;

  bool substitute(Key k);
  void remember(Key k) { substitutions.push_back(k); }
  void number(int64_t v) { out += v < 0 ? "n" + std::to_string(-v) : std::to_string(v); }
  // _, 0_, 1_, ...
  void index(uint64_t n) { out += (n ? std::to_string(n - 1) : "") + "_"; }
  void discriminator(uint32_t n);
  void sourceName(std::string_view s) { out += std::to_string(s.size()), out += s; }
  void addTags(std::span<const std::string_view> list);
  void operatorName(const Function &f);
  void unqualifiedName(const Decl &d);
  void nestedName(const Decl &d);
  void methodQualifiers(const Function &f);
  void prefix(const Decl *d);
  void prefixOf(const Decl &d);
  void templateTags(const Template &t);
  void templatePrefix(const Template &t);
  void templateName(const Decl *t);
  bool standardName(const Decl &d);
  // `of`: the template that they are for, if that matters.
  void templateArgs(std::span<const TemplateArg> args, const Template *of = nullptr);
  void parameter(const Template &of, size_t i, const TemplateArg &a);
  // `with_type`: also a conversion to the type of the parameter.
  void templateArg(const TemplateArg &a, bool with_type = false);
  // The variable or field that is the prefix of a lambda, or null.
  const Decl *closurePrefix(const Decl &d) const { return is_apple ? nullptr : initializedBy(d); }
  void dependentArgs(const Template *of, std::span<const TemplateArg> args);
  // `is_argument`: it is the whole argument of a template.
  void address(const TemplateArg &a, bool is_argument = false);
  void part(const Variable &v, QualType type, uint64_t at, const Field *bit_field);
  void floatBits(unsigned __int128 v, QualType type);
  void localName(const Function &f, const Decl &d);
  void parameterWith(const Decl &d);
  void parameters(QualType f);
  void result(QualType f);
  void functionType(QualType f);
  void dependentType(const Identifier &id);
  void dependentName(QualType t);
  void dependentScope(QualType t, bool is_template = false);
  void expression(const TemplateArg &a);
  void encodedText(const EncodedText &e);
  void clause(const EncodedConstraints &c, const EncodedText &e);
  const Decl *memberOf(QualType t) const;
  void templateParam(uint64_t n);
  void typeConstraint(const Decl &d, std::span<const TemplateArg> args);
  void text(const Identifier &id);

public:
  void sequence(uint64_t n);
  std::string out;
  Variant variant = Variant::Complete;

  void object(const Variable &v);
  void objectValue(const Variable &v);

  Mangler(bool is_apple, uint32_t num_outer_lists = 0) : num_outer_lists(num_outer_lists), is_apple(is_apple) {
    substitutions.reserve(16), out.reserve(256);
  }

  void name(const Decl &d);
  void nameWithTags(const Entity &e);
  void encoding(const Entity &e);
  void declaration(const TemplateParam &p);
  void declarations(TemplateParams params);
  void constraint(const TemplateParam &p);
  void lambdaName(const Record &r);
  void type(QualType t);
};
} // namespace

//===----------------------------------------------------------------------===//
// Substitutions
//===----------------------------------------------------------------------===//

void Mangler::sequence(uint64_t n) {
  // _, 0_, 1_, ... in base 36.
  if (n) {
    std::string digits;
    for (--n; digits.empty() || n; n /= 36)
      digits.insert(digits.begin(), "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[n % 36]);
    out += digits;
  }
  out += '_';
}

bool Mangler::substitute(Key k) {
  for (size_t i = 0; i != substitutions.size(); ++i)
    if (substitutions[i] == k) {
      out += 'S';
      sequence(i);
      return true;
    }
  return false;
}

void Mangler::discriminator(uint32_t n) {
  if (n)
    out += n - 1 < 10 ? "_" + std::to_string(n - 1) : "__" + std::to_string(n - 1) + "_";
}

//===----------------------------------------------------------------------===//
// ABI tags
//===----------------------------------------------------------------------===//

void Mangler::addTags(std::span<const std::string_view> list) {
  std::vector<std::string_view> sorted(list.begin(), list.end());
  std::sort(sorted.begin(), sorted.end());
  sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
  for (std::string_view t : sorted) {
    out += 'B';
    sourceName(t);
    tags.insert(t);
  }
}

// The tags that a type or declaration shows. Each class is looked at once.
class TagCollector {
  std::set<std::string_view> &tags;
  std::vector<const Decl *> visited;

public:
  TagCollector(std::set<std::string_view> &tags) : tags(tags) {}
  void add(const Decl *d) {
    for (; d; d = scopeOf(*d)) {
      std::span<const std::string_view> own;
      if (d->kind == DeclKind::Namespace)
        own = as<NamespaceDecl>(d)->abi_tags;
      else if (d->kind == DeclKind::Record)
        own = as<Record>(d)->abi_tags;
      tags.insert(own.begin(), own.end());
      const Instance *i = instanceOf(*d);
      if (!i || i->args.empty())
        continue;
      if (std::find(visited.begin(), visited.end(), d) != visited.end())
        return;
      visited.push_back(d);
      for (const TemplateArg &a : i->args)
        add(a);
    }
  }
  void add(const TemplateArg &a) {
    if (a.kind == TemplateArg::Pack)
      for (const TemplateArg &e : a.elements())
        add(e);
    else if (a.kind == TemplateArg::Type)
      add(a.type);
  }
  void add(QualType t) {
    if (!t || t->is_dependent)
      return;
    if (t->isRecord() || t->isEnum())
      return add(t->isRecord() ? static_cast<const Decl *>(t->record) : t->enumeration);
    for (QualType p : t->params)
      add(p);
    add(t.element());
  }
};

//===----------------------------------------------------------------------===//
// Names
//===----------------------------------------------------------------------===//

void Mangler::operatorName(const Function &f) {
  out += operatorCode(f.op, f.type->params.size() + (f.parent && !f.is_static_member) == 1, f.is_array_operator);
}

// Of a template.
void Mangler::declarations(TemplateParams params) {
  out += "Tt";
  const bool outer = std::exchange(shows_lists, true);
  for (const TemplateParam &p : params)
    declaration(p);
  shows_lists = outer;
  out += 'E';
}

void Mangler::declaration(const TemplateParam &p) {
  if (p.is_fixed) {
    for (TemplateParam e : p.elements)
      e.is_pack = false, declaration(e);
    return;
  }
  out += p.is_pack ? "Tp" : "";
  switch (p.kind) {
  case TemplateParam::Type:
    out += p.concept_decl && !is_apple ? "Tk" : "Ty";
    if (p.concept_decl && !is_apple)
      constraint(p);
    break;
  case TemplateParam::Value: {
    out += "Tn";
    const QualType t = p.type->kind == TypeKind::PackExpansion ? p.type.element() : p.type;
    if (p.concept_decl && !is_apple)
      out += "Dk", constraint(p);
    else if (t->kind == TypeKind::TemplateId && t->args.empty())
      templateName(t->decl);
    else
      type(t);
    break;
  }
  case TemplateParam::Template:
    declarations(p.params);
  }
}

void Mangler::constraint(const TemplateParam &p) {
  const bool outer = std::exchange(shows_lists, true);
  if (p.concept_args.empty())
    name(*p.concept_decl);
  else
    typeConstraint(*p.concept_decl, p.concept_args);
  shows_lists = outer;
}

void Mangler::lambdaName(const Record &r) {
  if (r.is_private_lambda)
    return sourceName("$_" + std::to_string(r.local_number));
  out += "Ul";
  const EncodedConstraints *const c = r.call_template ? r.call_operator->constraints() : nullptr;
  if (r.call_template)
    for (const TemplateParam &p : c && !c->params.empty() ? c->params : r.call_template->params)
      if (!p.is_invented)
        declaration(p);
  if (c)
    clause(*c, c->clause);
  if (r.call_operator)
    parameters(r.call_operator->type);
  out += 'E';
  index(r.local_number);
}

// A static function or variable of a namespace: another file can have the same name.
static bool isStatic(const Decl &d) {
  if (d.kind != DeclKind::Function && d.kind != DeclKind::Variable)
    return false;
  if (as<Entity>(d).linkage != Linkage::Internal || functionAround(d))
    return false;
  // Not in unnamed namespaces, whose own part of the name says it.
  for (const Decl *scope = scopeOf(d); scope; scope = scopeOf(*scope))
    if (scope->kind != DeclKind::Namespace || as<NamespaceDecl>(scope)->is_internal)
      return false;
  return true;
}

// The constructor that a class inherits with this one, maybe through others.
static const Function *inheritedWith(const Function &f) {
  const Function *g = f.inherited();
  while (g && g->inherited())
    g = g->inherited();
  return g;
}

static bool isBoundObject(const Decl &d) { return d.kind == DeclKind::Variable && as<Variable>(d).is_binding; }

void Mangler::unqualifiedName(const Decl &d) {
  if (d.kind == DeclKind::Function) {
    const Function &f = as<Function>(d);
    out += friendOf(f) ? "F" : "";
    switch (f.function_kind) {
    case FunctionKind::Constructor: {
      const Function *const from = inheritedWith(f);
      out += from ? "CI" : "C";
      out += variant == Variant::Base ? '2' : '1';
      if (from)
        name(*from->parent);
      if (const Instance *i = from ? instanceOf(*from) : nullptr; i && i->from)
        templateArgs(i->args, i->from);
      return addTags(f.attrs.rare->abi_tags);
    }
    case FunctionKind::Destructor:
      out += variant == Variant::Base ? "D2" : variant == Variant::Complete ? "D1" : "D0";
      return addTags(f.attrs.rare->abi_tags);
    case FunctionKind::Conversion:
      out += "cv";
      if (const Instance *i = instanceOf(d); i && f.lambda_link()) {
        out += f.type.element().element().isNoexcept() ? "PDoF" : "PF";
        result(i->from->function->type), parameters(i->from->function->type);
        out += 'E';
        return;
      }
      type(f.instance && f.instance->from ? f.instance->from->function->type.element()
           : f.rare->written_result       ? f.rare->written_result
                                          : f.type.element());
      return addTags(f.attrs.rare->abi_tags);
    case FunctionKind::Operator:
      operatorName(f);
      return addTags(f.attrs.rare->abi_tags);
    case FunctionKind::Literal:
      out += "li";
      sourceName(f.name->name.substr(f.name->name.find('"') + 2));
      return addTags(f.attrs.rare->abi_tags);
    case FunctionKind::Plain:
      break;
    }
  }
  if (d.kind == DeclKind::Namespace) {
    sourceName(d.name ? d.name->name : "_GLOBAL__N_1");
    for (std::string_view t : as<NamespaceDecl>(d).abi_tags)
      tags.insert(t);
    return;
  }
  if (d.kind == DeclKind::Record) {
    const Record &r = as<Record>(d);
    if (r.is_lambda) {
      if (const Decl *variable = is_apple ? initializedBy(r) : nullptr; variable && variable->name) {
        sourceName(variable->name->name);
        if (const Instance *i = instanceOf(*variable); i && i->from)
          templateArgs(i->args, i->from);
        out += 'M';
      }
      return lambdaName(r);
    }
    if (!r.name && (r.function || scopeOf(r))) {
      out += "Ut";
      return index(r.local_number);
    }
    if (!r.name)
      return sourceName("$_" + std::to_string(r.local_number));
    sourceName(r.name->name);
    return addTags(r.abi_tags);
  }
  if (d.kind == DeclKind::Enum && !d.name) {
    const Enum &e = as<Enum>(d);
    if (!e.function && !scopeOf(e))
      return sourceName("$_e" + std::to_string(e.local_number));
    out += "Ut";
    return index(e.local_number);
  }
  if (!d.name)
    return sourceName("$_");
  if (isStatic(d) && !isBoundObject(d))
    out += 'L';
  // The object of a structured binding is named as the names together are encoded.
  isBoundObject(d) ? void(out += d.name->name) : sourceName(d.name->name);
  if (d.kind == DeclKind::Function || d.kind == DeclKind::Variable)
    addTags(as<Entity>(d).attrs.rare->abi_tags);
}

static bool isCharTraits(QualType t, std::string_view name) {
  if (!t->isRecord() || !t->record->instance || !isStd(scopeOf(*t->record)) || t->record->name->name != name)
    return false;
  std::span<const TemplateArg> args = t->record->instance->args;
  return args.size() == 1 && args[0].kind == TemplateArg::Type && args[0].type->kind == TypeKind::Char;
}

// The short names of the most common classes.
bool Mangler::standardName(const Decl &d) {
  if (!isStd(scopeOf(d)) || !d.name || (d.kind != DeclKind::Record && d.kind != DeclKind::Template))
    return false;
  const std::string_view name = d.name->name;
  if (d.kind == DeclKind::Template) {
    if (name != "allocator" && name != "basic_string")
      return false;
    out += name == "allocator" ? "Sa" : "Sb";
    return true;
  }
  const Instance *i = as<Record>(d).instance;
  if (!i || i->args.size() < 2 || i->args[0].kind != TemplateArg::Type || i->args[0].type->kind != TypeKind::Char ||
      i->args[1].kind != TemplateArg::Type || !isCharTraits(i->args[1].type, "char_traits"))
    return false;
  if (name == "basic_string" && i->args.size() == 3 && i->args[2].kind == TemplateArg::Type &&
      isCharTraits(i->args[2].type, "allocator"))
    out += "Ss";
  else if (name == "basic_istream" && i->args.size() == 2)
    out += "Si";
  else if (name == "basic_ostream" && i->args.size() == 2)
    out += "So";
  else if (name == "basic_iostream" && i->args.size() == 2)
    out += "Sd";
  else
    return false;
  return true;
}

void Mangler::prefix(const Decl *d) {
  if (!d)
    return;
  if (isStd(d)) {
    out += "St";
    return;
  }
  if (standardName(*d) || substitute({d, 0}))
    return;
  if (const Function *f = functionAround(*d)) {
    localName(*f, *d);
  } else if (const Instance *i = instanceOf(*d); i && i->from) {
    templatePrefix(*i->from);
    templateArgs(i->args, i->from);
  } else {
    prefixOf(*d);
    unqualifiedName(*d);
  }
  remember({d, 0});
}

// The scope of `d`, and the variable around a lambda.
void Mangler::prefixOf(const Decl &d) {
  const Decl *variable = closurePrefix(d);
  if (!variable)
    return prefix(scopeOf(d));
  if (substitute({variable, 0}))
    return;
  if (const Instance *i = instanceOf(*variable); i && i->from) {
    templatePrefix(*i->from);
    templateArgs(i->args, i->from);
  } else {
    prefix(scopeOf(d));
    unqualifiedName(*variable);
  }
  out += 'M';
  remember({variable, 0});
}

void Mangler::templateTags(const Template &t) {
  if (t.function)
    addTags(t.function->attrs.rare->abi_tags);
  else if (tagged && tagged->instance && tagged->instance->from == &t)
    addTags(tagged->attrs.rare->abi_tags);
  else
    addTags(t.abi_tags);
}

void Mangler::templatePrefix(const Template &t) {
  const Template &primary = t.primary ? *t.primary : t;
  if (standardName(primary) || substitute({&primary, 0}))
    return;
  if (t.template_kind == Template::Param) {
    templateParam(t.index);
  } else {
    prefix(scopeOf(primary));
    out += friendOf(primary) ? "F" : "";
    sourceName(primary.name->name);
    templateTags(primary);
  }
  remember({&primary, 0});
}

// As an argument or before arguments.
void Mangler::templateName(const Decl *d) {
  const Template &t = as<Template>(*d);
  const Decl *scope = scopeOf(t);
  if (t.dependent) {
    // Written as in an expression.
    out += "sr";
    return dependentScope(t.dependent, /*is_template=*/true);
  }
  if (t.template_kind == Template::Param || !scope || isStd(scope))
    return templatePrefix(t);
  if (standardName(t) || substitute({&t, 0}))
    return;
  out += 'N';
  prefix(scope);
  sourceName(t.name->name);
  templateTags(t);
  out += 'E';
  remember({&t, 0});
}

void Mangler::methodQualifiers(const Function &f) {
  if (f.hasExplicitObject())
    out += 'H';
  // __restrict tells no overloads apart, but the type of a pointer to a member has it.
  if (f.type->method_quals & QualType::Volatile)
    out += 'V';
  if (f.type->method_quals & QualType::Const)
    out += 'K';
  if (f.type->ref_qualifier)
    out += f.type->ref_qualifier == 1 ? 'R' : 'O';
}

void Mangler::nestedName(const Decl &d) {
  out += 'N';
  const Function *const f = d.kind == DeclKind::Function ? as<Function>(&d) : nullptr;
  if (f)
    methodQualifiers(*f);
  const Instance *i = f && f->inherited() ? nullptr : instanceOf(d);
  if (i && i->from) {
    if (f && (f->function_kind != FunctionKind::Plain || f->lambda_link())) {
      const Template *t = i->from;
      if (!substitute({t, 0})) {
        prefix(scopeOf(*t));
        unqualifiedName(d);
        remember({t, 0});
      }
    } else {
      templatePrefix(*i->from);
    }
    templateArgs(i->args, i->from);
  } else {
    prefixOf(d);
    unqualifiedName(d);
  }
  out += 'E';
}

// The number of the parameter counts from the last one.
void Mangler::parameterWith(const Decl &d) {
  const Variable *p = defaultArgumentWith(d);
  if (!p)
    return;
  const std::span<Variable *const> params = p->function->params;
  out += 'd';
  index(uint32_t(params.end() - std::ranges::find(params, p) - 1));
}

void Mangler::localName(const Function &f, const Decl &d) {
  out += 'Z';
  const Variant own = std::exchange(variant, Variant::Complete);
  encoding(f);
  variant = own;
  out += 'E';
  parameterWith(d);
  if (d.kind == DeclKind::Record && as<Record>(d).is_lambda)
    return lambdaName(as<Record>(d));
  unqualifiedName(d);
  if (const Instance *i = instanceOf(d); i && i->from)
    templateArgs(i->args, i->from);
  const uint32_t n = d.kind == DeclKind::Record     ? (d.name ? as<Record>(d).local_number : 0)
                     : d.kind == DeclKind::Variable ? as<Variable>(d).local_number
                     : d.kind == DeclKind::Enum     ? as<Enum>(d).local_number
                                                    : 0;
  discriminator(n);
}

void Mangler::name(const Decl &d) {
  if (const Function *f = functionAround(d))
    return localName(*f, d);
  const Decl *scope = scopeOf(d);
  // A member of a local class.
  if (const Decl *outer = scope; outer && outer->kind == DeclKind::Record) {
    std::vector<const Decl *> path;
    while (outer && outer->kind == DeclKind::Record && !functionAround(*outer))
      outer = scopeOf(*outer);
    if (outer && outer->kind == DeclKind::Record) {
      const Function *f = functionAround(*outer);
      out += 'Z';
      const Variant own = std::exchange(variant, Variant::Complete);
      encoding(*f);
      variant = own;
      out += 'E';
      parameterWith(*outer);
      out += 'N';
      if (d.kind == DeclKind::Function)
        methodQualifiers(as<Function>(d));
      auto add = [&](auto &self, const Decl *e) -> void {
        if (e != &d && substitute({e, 0}))
          return;
        const Decl *const field = closurePrefix(*e);
        const bool has_prefix = field && substitute({field, 0});
        if (e != outer && !has_prefix)
          self(self, scopeOf(*e));
        if (field && !has_prefix) {
          unqualifiedName(*field);
          out += 'M';
          remember({field, 0});
        }
        unqualifiedName(*e);
        if (const Instance *i = instanceOf(*e); i && i->from) {
          if (e == &d)
            remember({i->from, 0});
          templateArgs(i->args, i->from);
        }
        if (e != &d)
          remember({e, 0});
      };
      add(add, &d);
      out += 'E';
      if (outer->name && !as<Record>(outer)->is_lambda)
        discriminator(as<Record>(outer)->local_number);
      return;
    }
  }
  if (closurePrefix(d) || (scope && !isStd(scope)))
    return nestedName(d);
  if (standardName(d))
    return;
  if (const Instance *i = instanceOf(d); i && i->from) {
    if (d.kind == DeclKind::Function && as<Function>(d).function_kind != FunctionKind::Plain) {
      if (scope)
        out += "St";
      unqualifiedName(d);
      remember({i->from, 0});
    } else {
      templatePrefix(*i->from);
    }
    return templateArgs(i->args, i->from);
  }
  if (scope)
    out += "St";
  unqualifiedName(d);
}

//===----------------------------------------------------------------------===//
// Template arguments
//===----------------------------------------------------------------------===//

void Mangler::templateArgs(std::span<const TemplateArg> args, const Template *of) {
  // Functions can differ only in their parameters.
  const bool has_params = of && of->template_kind == Template::Function && of->function &&
                          !(of->function->parent && of->function->parent->is_lambda) &&
                          args.size() == of->params.size();
  out += 'I';
  for (size_t i = 0; i != args.size(); ++i) {
    if (has_params && !is_apple)
      parameter(*of, i, args[i]);
    templateArg(args[i], has_params && !is_apple);
  }
  if (has_params && of->function->constraints())
    clause(*of->function->constraints(), of->function->constraints()->clause);
  out += 'E';
}

// The arguments of a dependent specialization of `of`, which is null for T::template X<3>.
void Mangler::dependentArgs(const Template *of, std::span<const TemplateArg> args) {
  if (!is_apple)
    return templateArgs(args);
  // While the type of its parameter is unknown, 3 is an expression for Apple clang: Li3E => XLi3EE.
  bool is_open = !of;
  auto argument = [&](const TemplateArg &a, bool is_expression) {
    out += is_expression ? "X" : "";
    templateArg(a);
    out += is_expression ? "E" : "";
  };
  out += 'I';
  for (size_t i = 0; i != args.size(); ++i) {
    const TemplateArg &a = args[i];
    const TemplateParam *const p =
        !of || of->params.empty() ? nullptr : &of->params[std::min(i, of->params.size() - 1)];
    const bool is_unknown = is_open && (!p || (p->kind == TemplateParam::Value && p->type->is_dependent));
    if (is_unknown && a.kind == TemplateArg::Pack) {
      out += 'J';
      for (const TemplateArg &e : a.elements())
        argument(e, e.kind == TemplateArg::Integer);
      out += 'E';
    } else {
      argument(a, is_unknown && a.kind == TemplateArg::Integer);
    }
    is_open |= a.kind == TemplateArg::Type && a.type->is_dependent;
  }
  out += 'E';
}

// The declaration of a parameter if the argument does not show it.
void Mangler::parameter(const Template &of, size_t i, const TemplateArg &a) {
  const TemplateParam &p = of.params[i];
  if (p.kind == TemplateParam::Template) {
    const TemplateArg *const first = a.kind != TemplateArg::Pack ? &a : a.count ? a.pack : nullptr;
    Mangler own(is_apple), given(is_apple, 1);
    own.declarations(p.params);
    if (first)
      given.declarations(as<Template>(first->decl)->params);
    if (p.is_fixed || own.out != given.out)
      declaration(p);
    return;
  }
  if (p.kind == TemplateParam::Type) {
    if (p.concept_decl) {
      const EncodedConstraints *c = of.function->constraints();
      const Template *const outer = std::exchange(around, c ? c->around : nullptr);
      declaration(c && !c->params.empty() ? c->params[i] : p);
      around = outer;
    }
    return;
  }
  const QualType t = p.type->kind == TypeKind::PackExpansion ? p.type.element() : p.type;
  const bool is_deduced = t->is_dependent || t->isAuto() ||
                          ((t->isPointer() || t->isReference() || t->isMemberPointer()) && t.element()->isAuto());
  if (is_deduced || p.is_fixed || (a.kind == TemplateArg::Pack && !a.count))
    declaration(p);
}

// Of what an address names.
static QualType objectType(const TemplateArg &a) {
  const QualType own = a.decl->type;
  return own->isReference() ? own.element() : own;
}

// The address is that of the entity, not of a part of it.
static bool isWhole(const TemplateArg &a) {
  if (a.type->isMemberPointer())
    return true;
  const QualType own = objectType(a), to = a.type.element();
  return !a.value && (a.decl->kind == DeclKind::Function || own->canonical == to->canonical ||
                      (own->isArray() && to->isArray() && own->count == to->count &&
                       own.element()->canonical == to.element()->canonical));
}

static bool isConverted(const TemplateArg &a) {
  const QualType own = objectType(a), to = a.type.element();
  return isWhole(a) && (own->canonical != to->canonical || own.quals() != to.quals());
}

void Mangler::address(const TemplateArg &a, bool is_argument) {
  // template <char *P> with an array: Apple clang does not write that the address is that of the first element.
  auto is_decayed = [&] {
    const QualType own = objectType(a);
    return own->isArray() && !a.value && own.element()->canonical == a.type.element()->canonical;
  };
  const bool is_whole = isWhole(a) || (is_apple && is_argument && is_decayed());
  // The class that has the member. It can be a base or a derived class of the class in the pointer type.
  const Record *const own = !a.type->isMemberPointer()         ? nullptr
                            : a.decl->kind == DeclKind::Field ? memberClass(as<Field>(*a.decl)).first
                                                              : as<Function>(a.decl)->parent;
  const bool is_of_other = own && own != a.type->params[0]->record;
  if (is_of_other)
    out += "mc", type(a.type.unqualified());
  if (!a.type->isReference())
    out += "ad";
  if (!is_whole) {
    out += "so";
    type(a.type.element());
  }
  out += "L_Z";
  if (a.decl->kind == DeclKind::Field)
    name(*a.decl);
  else if (a.decl->kind == DeclKind::Variable && !a.decl->name)
    object(as<Variable>(*a.decl));
  else
    encoding(as<Entity>(*a.decl));
  out += 'E';
  if (is_of_other) {
    if (a.value)
      number(int64_t(a.value));
    out += 'E';
  }
  if (!is_whole) {
    if (a.value)
      number(int64_t(a.value));
    if (a.decl->kind == DeclKind::Variable && a.value == sizeOf(objectType(a)))
      out += 'p';
    out += 'E';
  }
}

void Mangler::floatBits(unsigned __int128 v, QualType type) {
  const unsigned digits = type->kind == TypeKind::LongDouble ? 20 : 2 * sizeOf(type);
  for (unsigned i = digits; i--;)
    out += "0123456789abcdef"[unsigned(v >> (4 * i)) & 15];
}

static bool isNamed(const Field *f) { return f->name || f->is_anonymous; }
static bool hasNamedMember(const Record &r) { return std::ranges::any_of(r.fields, isNamed); }
static bool isFirstMember(const Field &f, const Record &r) { return *std::ranges::find_if(r.fields, isNamed) == &f; }

static const Field *activeMember(const Variable &v, uint64_t offset, const Record &r) {
  const auto m = std::ranges::find_if(v.active_members(),
                                      [&](const ActiveMember &m) { return m.offset == offset && m.record == &r; });
  return m == v.active_members().end() ? nullptr : m->field;
}

// Of a member without a name: that of the first one in it.
static const Identifier *nameInside(const Field &f) {
  if (!f.is_anonymous)
    return f.name;
  for (const Field *inner : f.type->record->fields)
    if (const Identifier *name = nameInside(*inner))
      return name;
  return nullptr;
}

// The value of the part of the type at `at` in the object, whose initializer has only what is not 0.
void Mangler::part(const Variable &v, QualType t, uint64_t at, const Field *bit_field) {
  const Body &body = *v.body;
  const Node &list = body[v.init];
  const std::span<const Init> all(body.inits.begin() + uint32_t(list.b), uint32_t(list.c));
  auto in_range = [&](uint64_t begin, uint64_t size, const Field *f) {
    return std::find_if(all.begin(), all.end(), [&](const Init &i) {
      const Node &n = body[i.value];
      // Ignore null pointers to members (-1), which are mangled like other zero values, and an InitList with ZeroFirst,
      // which has no value.
      if (n.is(NodeKind::String) || n.is(NodeKind::InitList) ||
          (n.is(NodeKind::IntConst) && n.type->isMemberPointer() && int64_t(n.int_value) == -1))
        return false;
      return f ? i.bit_field == f && i.offset == begin : i.offset >= begin && i.offset < begin + size;
    });
  };
  auto is_zero = [&](QualType type, uint64_t begin, const Field *f) {
    if (in_range(begin, sizeOf(type), f) != all.end())
      return false;
    // Only the first member of a union can be.
    if (!f && type->isAggregate() && std::ranges::any_of(v.active_members(), [&](const ActiveMember &m) {
          return m.offset >= begin && m.offset < begin + sizeOf(type) &&
                 mayHaveObject(type, m.offset - begin, *m.record) &&
                 (m.field ? !isFirstMember(*m.field, *m.record) : hasNamedMember(*m.record));
        }))
      return false;
    // An array may be a string.
    return std::none_of(all.begin(), all.end(), [&](const Init &i) {
      const Node &n = body[i.value];
      const uint64_t size = sizeOf(type), end = i.offset + sizeOf(n.type);
      if (!n.is(NodeKind::String) || begin + size <= i.offset || begin >= end)
        return false;
      const auto bytes = body.strings[uint32_t(n.a)].bytes;
      for (uint64_t j = std::max(begin, i.offset); j < begin + size && j - i.offset < bytes.size(); ++j)
        if (bytes[j - i.offset])
          return true;
      return false;
    });
  };
  if (t->isRecord() && t->record->is_union) {
    const Record &r = *t->record;
    const Field *const f = activeMember(v, at, r);
    out += f ? "tl" : "L", type(t.unqualified());
    if (f && !(isFirstMember(*f, r) && is_zero(f->type, at, f->is_bit_field ? f : nullptr))) {
      out += "di";
      if (const Identifier *name = nameInside(*f))
        sourceName(name->name);
      part(v, f->type, at, f->is_bit_field ? f : nullptr);
    }
    out += 'E';
    return;
  }
  if (t->isRecord()) {
    const Record &r = *t->record;
    out += "tl", type(t.unqualified());
    size_t num_fields = r.fields.size(), num_bases = r.bases.size();
    auto field_is_zero = [&](const Field &f) {
      return (f.is_bit_field && !f.name) ||
             is_zero(f.type, f.is_bit_field ? at : at + f.offset, f.is_bit_field ? &f : nullptr);
    };
    while (num_fields && field_is_zero(*r.fields[num_fields - 1]))
      --num_fields;
    while (!num_fields && num_bases &&
           is_zero(r.bases[num_bases - 1].record->type, at + r.bases[num_bases - 1].offset, nullptr))
      --num_bases;
    for (const BaseClass &b : r.bases.first(num_bases))
      part(v, b.record->type, at + b.offset, nullptr);
    for (const Field *f : r.fields.first(num_fields))
      if (!f->is_bit_field || f->name)
        part(v, f->type, f->is_bit_field ? at : at + f->offset, f->is_bit_field ? f : nullptr);
    out += 'E';
    return;
  }
  if (t->isArray() || t->isVector()) {
    const QualType element = t.element();
    const uint64_t size = sizeOf(element);
    out += "tl", drops_quals = t->isArray(), type(t.unqualified()), drops_quals = false;
    uint64_t count = t->count;
    while (count && is_zero(element, at + (count - 1) * size, nullptr))
      --count;
    for (uint64_t i = 0; i != count; ++i)
      part(v, element, at + i * size, nullptr);
    out += 'E';
    return;
  }
  auto number_of = [](QualType type, unsigned __int128 bits) {
    const unsigned unused = 128 - 8 * sizeOf(type);
    const bool is_signed = type->isInteger() && isSigned(type);
    return TemplateArg::ofInteger(type.unqualified(), is_signed ? __int128(bits << unused) >> unused : __int128(bits));
  };
  if (t->isComplex()) {
    ConstantValue value;
    if (auto i = in_range(at, sizeOf(t), bit_field); i != all.end())
      Evaluator(body).evaluate(i->value, value);
    out += "tl", type(t.unqualified());
    if (value.bits || value.imaginary)
      templateArg(number_of(t.element(), value.bits));
    if (value.imaginary)
      templateArg(number_of(t.element(), value.imaginary));
    out += 'E';
    return;
  }
  // A null pointer to a member has no part, one to the first member has.
  TemplateArg a = TemplateArg::ofInteger(t.unqualified(), t->isMemberPointer() ? -1 : 0);
  if (auto i = in_range(at, sizeOf(t), bit_field); i != all.end()) {
    const Node &n = body[i->value];
    ConstantValue value;
    if (n.is(NodeKind::MemberConstant)) {
      a.value = int32_t(uint32_t(n.b)), a.decl = n.decl;
      if (n.decl)
        a.kind = TemplateArg::Address;
    } else if (Evaluator(body).evaluate(i->value, value)) {
      a.value = number_of(t, value.bits).value;
      a.decl = value.decl;
      if (value.decl)
        a.kind = TemplateArg::Address;
    }
    // A pointer to a field is its offset.
    if (t->isMemberPointer() && a.kind == TemplateArg::Integer && a.value >= 0)
      if (const Field *f = fieldAt(t, a.value))
        a.kind = TemplateArg::Address, a.decl = f, a.value -= memberClass(*f).second;
  } else {
    for (const Init &i : all) {
      const Node &n = body[i.value];
      if (!n.is(NodeKind::String) || at < i.offset || at >= i.offset + sizeOf(n.type))
        continue;
      uint64_t c = 0;
      const auto bytes = body.strings[uint32_t(n.a)].bytes;
      if (at - i.offset + sizeOf(t) <= bytes.size())
        memcpy(&c, bytes.data() + (at - i.offset), sizeOf(t));
      a.value = isSigned(t) ? int64_t(c << (64 - 8 * sizeOf(t))) >> (64 - 8 * sizeOf(t)) : c;
    }
  }
  a.kind == TemplateArg::Address ? address(a) : templateArg(a);
}

// The argument of a template that is an object of a class.
void Mangler::object(const Variable &v) {
  out += "TA";
  objectValue(v);
}

// A union without a value is a literal.
void Mangler::objectValue(const Variable &v) {
  const QualType t = v.type.unqualified();
  const bool is_literal = t->isRecord() && t->record->is_union && !activeMember(v, 0, *t->record);
  if (!is_literal)
    out += 'X';
  part(v, t, 0, nullptr);
  if (!is_literal)
    out += 'E';
}

void Mangler::templateArg(const TemplateArg &a, bool with_type) {
  if (a.is_expansion && a.kind != TemplateArg::Type && a.kind != TemplateArg::Tokens)
    out += "Dp";
  switch (a.kind) {
  // The last two are gone before anything has a name.
  case TemplateArg::None:
  case TemplateArg::Invalid:
  case TemplateArg::Trees:
    return;
  case TemplateArg::Type:
    return type(a.type);
  case TemplateArg::Integer:
    out += 'L';
    type(a.type.unqualified());
    if (a.type->isFloat())
      floatBits((unsigned __int128)a.value, a.type);
    else if (a.type->isMemberPointer() && a.value == -1)
      out += '0';
    else if (a.type->kind == TypeKind::NullPtr)
      out += '0';
    else if (a.value < 0 && isSigned(a.type))
      out += 'n', out += std::to_string((unsigned long long)-a.value);
    else
      out += std::to_string((unsigned long long)a.value);
    out += 'E';
    return;
  case TemplateArg::Address: {
    const bool is_converted = with_type && isConverted(a);
    const bool is_primary = a.type->isReference() && isWhole(a) && !is_converted;
    if (!is_primary)
      out += 'X';
    if (is_converted)
      out += "cv", type(a.type);
    address(a, /*is_argument=*/true);
    if (!is_primary)
      out += 'E';
    return;
  }
  case TemplateArg::Object:
    return objectValue(as<Variable>(*a.decl));
  case TemplateArg::Template:
    return templateName(a.decl);
  case TemplateArg::Pack:
    out += 'J';
    for (const TemplateArg &e : a.elements())
      templateArg(e, with_type);
    out += 'E';
    return;
  case TemplateArg::Tokens:
    // One declaration is written as its address.
    if (const auto *e = static_cast<const EncodedText *>(a.text->tag);
        e && !a.param && !a.is_expansion && e->parts.size() == 1 && e->parts[0].arg.kind == TemplateArg::Address)
      return templateArg(e->parts[0].arg);
    out += a.is_expansion ? "Xsp" : "X";
    expression(a);
    out += 'E';
    return;
  }
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

void Mangler::result(QualType f) {
  const bool outer = std::exchange(is_in_result, true);
  ++function_depth;
  type(f.element());
  --function_depth;
  is_in_result = outer;
}

void Mangler::parameters(QualType f) {
  const bool outer = std::exchange(is_in_result, false);
  ++function_depth;
  if (f->params.empty() && !f->is_variadic)
    out += 'v';
  for (QualType p : f->params)
    type(p);
  if (f->is_variadic)
    out += 'z';
  --function_depth;
  is_in_result = outer;
}

void Mangler::functionType(QualType f) {
  if (f->method_quals & QualType::Restrict)
    out += 'r';
  if (f->method_quals & QualType::Volatile)
    out += 'V';
  if (f->method_quals & QualType::Const)
    out += 'K';
  if (f->canonical->is_noexcept)
    out += "Do";
  out += 'F';
  result(f);
  parameters(f);
  if (f->ref_qualifier)
    out += f->ref_qualifier == 1 ? 'R' : 'O';
  out += 'E';
}

void Mangler::expression(const TemplateArg &a) {
  // Of a vector whose elements depend on parameters.
  if (a.kind == TemplateArg::Integer)
    return templateArg(a);
  // Its text is "T1_2" for the third one of the second list.
  if (a.param)
    return templateParam(strtoull(a.text->name.data() + 1, nullptr, 10) << 32 | (a.param - 1));
  text(*a.text);
}

void Mangler::typeConstraint(const Decl &d, std::span<const TemplateArg> args) {
  const Decl *scope = scopeOf(d);
  const bool is_nested = scope && !isStd(scope);
  out += is_nested ? "N" : "";
  templatePrefix(as<Template>(d));
  templateArgs(args);
  out += is_nested ? "E" : "";
}

void Mangler::clause(const EncodedConstraints &c, const EncodedText &e) {
  if (e.parts.empty() || is_apple)
    return;
  out += 'Q';
  // Here the parameters of the classes around a member are not replaced by their arguments.
  const bool outer = std::exchange(shows_lists, true);
  const Template *const outer_around = std::exchange(around, c.around);
  encodedText(e);
  shows_lists = outer, around = outer_around;
}

// `n`: the number of its list, if there is more than one, and its number in the list.
void Mangler::templateParam(uint64_t n) {
  if (const uint32_t level = shows_lists ? (n >> 32) + num_outer_lists : 0)
    out += "TL" + std::to_string(level - 1) + "_";
  else
    out += 'T';
  index(uint32_t(n));
}

void Mangler::encodedText(const EncodedText &e) {
  const bool outer = is_in_result;
  unsigned num_lists = 0;
  // "-> C<T>" in a requires expression is no expression.
  auto is_type_constraint = [&](const EncodedPart &p) { return &p != e.parts.data() && (&p)[-1].text == "R"; };
  for (const EncodedPart &p : e.parts)
    if (p.arg.kind == TemplateArg::Tokens)
      expression(p.arg);
    else if (p.arg.kind == TemplateArg::Template)
      name(*p.arg.decl);
    else if (p.arg.kind == TemplateArg::Type && p.arg.type->kind == TypeKind::TemplateId &&
             as<Template>(p.arg.type->decl)->template_kind == Template::Concept) {
      const bool is_entity = is_apple && !is_type_constraint(p);
      out += is_entity ? "L_Z" : "";
      typeConstraint(*p.arg.type->decl, p.arg.type->args);
      out += is_entity ? "E" : "";
    } else if (p.arg.kind != TemplateArg::None)
      templateArg(p.arg);
    else if (p.is_param) {
      const int nesting = function_depth - is_in_result - p.list_depth;
      out += nesting > 0 ? "fL" + std::to_string(nesting - 1) + "p" : "fp", out += p.text;
    } else {
      if (p.list == EncodedPart::List::Open)
        ++function_depth, ++num_lists, is_in_result = false;
      else if (p.list == EncodedPart::List::Suffix)
        is_in_result = true;
      else if (p.list == EncodedPart::List::Close)
        --function_depth, is_in_result = --num_lists || outer;
      out += p.text;
    }
}

void Mangler::text(const Identifier &id) {
  const auto *e = static_cast<const EncodedText *>(id.tag);
  if (e && !e->parts.empty())
    return encodedText(*e);
  // Not what other compilers write; the hash keeps functions apart.
  uint64_t h = 0xcbf29ce484222325;
  for (char c : id.name)
    h = (h ^ uint8_t(c)) * 0x100000001b3;
  out += "Lm" + std::to_string(h) + "E";
}

void Mangler::dependentName(QualType t) {
  if (!t->args.empty()) {
    dependentScope(t->params[0], /*is_template=*/true);
    return dependentArgs(nullptr, t->args);
  }
  dependentScope(t.element());
  sourceName(t->name->name);
}

// The class or enumeration if its name does not get the parameters of the class templates around it.
const Decl *Mangler::memberOf(QualType t) const {
  if (!around || t->kind != TypeKind::DependentName || !t->member)
    return nullptr;
  const Decl *outermost = nullptr;
  for (const Decl *d = scopeOf(*t->member); d && d->kind == DeclKind::Record && d->type->is_dependent; d = scopeOf(*d))
    outermost = d;
  return outermost && outermost->type->kind == TypeKind::TemplateId && outermost->type->decl == around ? t->member
                                                                                                       : nullptr;
}

// What is before the last name of a dependent one. `is_template`: before template arguments.
void Mangler::dependentScope(QualType t, bool is_template) {
  if (const Decl *d = memberOf(t))
    return prefix(d);
  if (t->kind == TypeKind::DependentName && t->args.empty() && is_apple) {
    // T::A in T::A::type is no candidate, and T::X in T::X<int> is substituted behind T.
    dependentScope(t.element());
    if (is_template && substitute({t.raw()->canonical, 0}))
      return;
    sourceName(t->name->name);
    if (is_template)
      remember({t.raw()->canonical, 0});
    return;
  }
  if (t->kind == TypeKind::DependentName) {
    if (substitute({t.raw()->canonical, 0}))
      return;
    dependentName(t);
    return remember({t.raw()->canonical, 0});
  }
  if (t->kind == TypeKind::TemplateId) {
    if (substitute({t.raw()->canonical, 0}))
      return;
    templatePrefix(as<Template>(*t->decl));
    dependentArgs(as<Template>(t->decl), t->args);
    return remember({t.raw()->canonical, 0});
  }
  if (t->isRecord())
    return prefix(t->record);
  type(t);
}

// decltype(expression), or a type that a builtin makes.
void Mangler::dependentType(const Identifier &id) {
  const auto *e = static_cast<const EncodedText *>(id.tag);
  const std::string_view first = e && !e->parts.empty() ? e->parts[0].text : std::string_view();
  if ((first.starts_with("u") && first.ends_with("I")) || first.starts_with("U") || first == "Dy" ||
      first.starts_with("DT"))
    return text(id);
  // Names and members are told from other expressions.
  const bool is_name = (e && !e->parts.empty() && e->parts[0].is_param) || first.starts_with("fp") ||
                       first.starts_with("fL") || first.starts_with("sr") || first == "dt" || first == "pt" ||
                       (!first.empty() && isdigit(first[0]));
  out += is_name ? "Dt" : "DT";
  text(id);
  out += 'E';
}

void Mangler::type(QualType t) {
  static constexpr const char *names[] = {"v", "b", "Du",    "Ds",       "Di", "w",  "c",  "a",     "h",  "s", "t", "i",
                                          "j", "l", "m",     "x",        "y",  "n",  "o",  "DF16_", "Dh", "f", "d", "e",
                                          "e", "g", "DF16b", "u6__mfp8", "Dn", "Da", "Dc", "Da",    "Da", "Da"};
  t = QualType(t.raw()->canonical, t.quals());
  if (t->kind == TypeKind::TemplateId && t->element)
    return type(t->element.with(t.quals()));
  if (const unsigned quals = t.quals()) {
    if (substitute({t.raw(), quals}))
      return;
    out += quals & QualType::Restrict ? "r" : "";
    out += quals & QualType::Volatile ? "V" : "";
    out += quals & QualType::Const ? "K" : "";
    type(t.unqualified());
    return remember({t.raw(), quals});
  }
  if (t->kind <= TypeKind::Dependent) {
    if (t->isAuto() && is_apple) {
      if (substitute({t.raw(), 0}))
        return;
      out += names[unsigned(t->kind)];
      return remember({t.raw(), 0});
    }
    if (t->isAuto() && t->decl) {
      out += t->kind == TypeKind::Auto ? "Dk" : "DK";
      return t->args.empty() ? name(*t->decl) : typeConstraint(*t->decl, t->args);
    }
    out += names[unsigned(t->kind)];
    return;
  }
  const Decl *const member = memberOf(t);
  if (t->isRecord() || t->isEnum() || member) {
    const Decl &d = member ? *member : t->isRecord() ? static_cast<const Decl &>(*t->record) : *t->enumeration;
    if (d.kind == DeclKind::Record && standardName(d))
      return;
    if (substitute({&d, 0}))
      return;
    name(d);
    return remember({&d, 0});
  }
  // Outside of clauses, the lists of parameters before the last one are gone.
  Key key{t.raw(), 0};
  if (t->kind == TypeKind::TemplateParam)
    key = {names, unsigned(t->count >> 32 << 17 | uint32_t(t->count) << 1 | t->is_variadic)};
  if (substitute(key))
    return;
  switch (t->kind) {
  case TypeKind::Complex:
    out += 'C';
    type(t.element());
    break;
  case TypeKind::Vector:
    if (t->neon != NeonKind::None) {
      const std::string text = neonName(*t.raw());
      number(text.size());
      out += text;
      break;
    }
    out += "Dv";
    if (t->args.empty())
      number(t->count);
    else
      expression(t->args[0]);
    out += '_';
    type(t.element());
    break;
  case TypeKind::Pointer:
    out += 'P';
    type(t.element());
    break;
  case TypeKind::LValueReference:
    out += 'R';
    type(t.element());
    break;
  case TypeKind::RValueReference:
    out += 'O';
    type(t.element());
    break;
  case TypeKind::MemberPointer:
    out += 'M';
    type(t->params[0]);
    // The type of a member function is not that of a function that looks the same, so it always has a number of its
    // own.
    if (t.element()->kind == TypeKind::Function)
      functionType(t.element()), remember({t.raw(), ~0u});
    else
      type(t.element());
    break;
  case TypeKind::Array:
    out += 'A';
    if (!t->args.empty())
      expression(t->args[0]);
    else if (!t->is_unbounded && !t->is_variable)
      number(t->count);
    out += '_';
    type(std::exchange(drops_quals, drops_quals && t.element()->isArray()) ? t.element().unqualified() : t.element());
    break;
  case TypeKind::Function:
    functionType(t);
    break;
  case TypeKind::Atomic:
    out += "U7_Atomic";
    type(t.element());
    break;
  case TypeKind::TemplateParam:
    templateParam(t->count);
    break;
  case TypeKind::TemplateId: {
    if (const QualType name = as<Template>(t->decl)->dependent) {
      out += 'N';
      dependentScope(name, /*is_template=*/true);
      dependentArgs(nullptr, t->args);
      out += 'E';
      break;
    }
    const Decl *scope = scopeOf(*t->decl);
    const bool is_nested = as<Template>(t->decl)->template_kind != Template::Param && scope && !isStd(scope);
    out += is_nested ? "N" : "";
    templatePrefix(as<Template>(*t->decl));
    if (!t->args.empty())
      dependentArgs(as<Template>(t->decl), t->args);
    out += is_nested ? "E" : "";
    // A in A(x), which deduces the arguments, is the template.
    if (t->args.empty())
      return;
    break;
  }
  case TypeKind::DependentName:
    out += 'N';
    dependentName(t);
    out += 'E';
    break;
  case TypeKind::DependentTokens:
    dependentType(*t->name);
    break;
  case TypeKind::PackExpansion:
    out += "Dp";
    type(t.element());
    break;
  default:
    out += '?';
  }
  remember(key);
}

//===----------------------------------------------------------------------===//
// Encodings
//===----------------------------------------------------------------------===//

// Its name in the object is the one in the source.
static bool hasPlainName(const Entity &e) {
  if (e.kind == DeclKind::Function && as<Function>(e).function_kind != FunctionKind::Plain)
    return false;
  return e.is_extern_c && e.linkage != Linkage::Internal;
}

// The tags of the type that nothing else in the name shows go behind it.
void Mangler::nameWithTags(const Entity &e) {
  const bool is_function = e.kind == DeclKind::Function;
  std::set<std::string_view> hidden, shown(e.attrs.rare->abi_tags.begin(), e.attrs.rare->abi_tags.end());
  TagCollector(hidden).add(is_function ? e.type.element() : e.type);
  if (hidden.empty())
    return name(e);
  TagCollector(shown).add(scopeOf(e));
  if (is_function)
    for (QualType p : e.type->params)
      TagCollector(shown).add(p);
  std::erase_if(hidden, [&](std::string_view t) { return shown.contains(t); });
  Entity &own = const_cast<Entity &>(e);
  RareAttributes with_hidden = *own.attrs.rare;
  std::vector<std::string_view> all(with_hidden.abi_tags.begin(), with_hidden.abi_tags.end());
  all.insert(all.end(), hidden.begin(), hidden.end());
  with_hidden.abi_tags = all;
  const RareAttributes *const declared = std::exchange(own.attrs.rare, &with_hidden);
  tagged = &e;
  name(e);
  own.attrs.rare = declared;
}

void Mangler::encoding(const Entity &e) {
  if (hasPlainName(e) || (e.kind == DeclKind::Function && !scopeOf(e) && e.name && e.name->name == "main")) {
    sourceName(e.name->name);
    return;
  }
  const bool is_function = e.kind == DeclKind::Function;
  const Function *f = is_function ? as<Function>(&e) : nullptr;
  const Instance *const instance = is_function ? instanceOf(e) : nullptr;
  const bool is_template = instance && instance->from;
  // As in clang, the name of a function is inside of a list, too.
  const bool outer = std::exchange(is_in_result, false);
  function_depth += is_function;
  if (is_template || (is_function && f->function_kind == FunctionKind::Conversion))
    name(e);
  else
    nameWithTags(e);
  function_depth -= is_function;
  if (!is_function) {
    is_in_result = outer;
    return;
  }
  if (e.attrs.rare->enable_if_token) {
    // Other compilers write the condition; the hash of its text keeps functions apart, too.
    const std::string qualifier = "enable_if_" + std::to_string(e.attrs.rare->enable_if_hash);
    out += "Ua" + std::to_string(qualifier.size()) + qualifier;
  }
  const bool is_pattern =
      is_template && instance->from->function && !(f->lambda_link() && f->function_kind == FunctionKind::Conversion);
  const QualType signature = is_pattern ? instance->from->function->type : e.type;
  if (is_template && f->function_kind != FunctionKind::Constructor && f->function_kind != FunctionKind::Destructor &&
      f->function_kind != FunctionKind::Conversion)
    result(signature);
  parameters(signature);
  // What a pointer to a lambda leads to has no clause.
  const bool is_invoker = f->lambda_link() && f->function_kind == FunctionKind::Plain;
  if (const EncodedConstraints *c = (is_template ? instance->from->function : f)->constraints(); c && !is_invoker) {
    // What is behind the parameters counts as the result does.
    is_in_result = true, ++function_depth;
    clause(*c, c->trailing_clause);
    --function_depth;
  }
  is_in_result = outer;
}

std::string mangle(const Entity &e, Variant variant, const Triple &target) {
  const Decl *scope = scopeOf(e);
  const bool is_plain_variable = e.kind == DeclKind::Variable && !scope && !functionAround(e) && !isBoundObject(e) &&
                                 !(e.instance && e.instance->from) && e.attrs.rare->abi_tags.empty() &&
                                 e.linkage != Linkage::Internal;
  if (hasPlainName(e) || !e.name || (!scope && e.name->name == "main" && e.kind == DeclKind::Function))
    return std::string(e.name ? e.name->name : "");
  Mangler m(target.isMacOS());
  m.variant = variant;
  if (is_plain_variable) {
    std::set<std::string_view> hidden;
    TagCollector(hidden).add(e.type);
    if (hidden.empty())
      return std::string(e.name->name);
  }
  m.out = "_Z";
  m.encoding(e);
  return std::move(m.out);
}

std::string mangleLambda(const Record &r, const Triple &target) {
  Mangler m(target.isMacOS());
  m.lambdaName(r);
  return std::move(m.out);
}

std::string mangleType(QualType t, const Triple &target) {
  Mangler m(target.isMacOS());
  m.type(t);
  return std::move(m.out);
}

std::string mangleSpecial(std::string_view prefix, QualType t, const Triple &target) {
  Mangler m(target.isMacOS());
  m.out = "_Z" + std::string(prefix);
  m.type(t);
  return std::move(m.out);
}

std::string mangleObject(const Variable &v, const Triple &target) {
  Mangler m(target.isMacOS());
  m.out = "_Z";
  m.object(v);
  return std::move(m.out);
}

std::string mangleVariable(std::string_view prefix, const Variable &v, const Triple &target) {
  Mangler m(target.isMacOS());
  m.out = "_Z" + std::string(prefix);
  m.nameWithTags(v);
  return std::move(m.out);
}

std::string mangleTemporary(const Variable &v, unsigned number, const Triple &target) {
  Mangler m(target.isMacOS());
  m.out = "_ZGR";
  m.name(v);
  m.sequence(number);
  return std::move(m.out);
}

std::string mangleConstructionTable(const Record &derived, uint64_t offset, const Record &base, const Triple &target) {
  Mangler m(target.isMacOS());
  m.out = "_ZTC";
  // Apple clang does not make the class a candidate for substitutions.
  target.isMacOS() ? m.name(derived) : m.type(derived.type);
  m.out += std::to_string(offset) + "_";
  m.type(base.type);
  return std::move(m.out);
}

std::string mangleThunk(const Function &f, Variant variant, Adjustment object, Adjustment result,
                        const Triple &target) {
  Mangler m(target.isMacOS());
  m.variant = variant;
  auto number = [](int64_t v) { return v < 0 ? "n" + std::to_string(-v) : std::to_string(v); };
  auto add = [&](const Adjustment &a) {
    if (a.table_offset)
      m.out += "v" + number(a.constant) + "_" + number(a.table_offset) + "_";
    else
      m.out += "h" + number(a.constant) + "_";
  };
  m.out = "_ZT";
  if (result)
    m.out += 'c';
  add(object);
  if (result)
    add(result);
  m.encoding(f);
  return std::move(m.out);
}
} // namespace lamvil::hir
