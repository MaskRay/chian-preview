//===- Encoding.cpp - Expressions that depend on template parameters ------===//
// Names of functions contain them in the form of the Itanium C++ ABI, section 5.1.6.
#include "Front/Unit.h"
#include "Front/Walk.h"
#include "HIR/Mangle.h"

namespace lamvil::front {
namespace {
// Writes an expression as in names: the same for each declaration of a template.
class Encoder {
  using Parts = std::vector<EncodedPart>;
  Unit &u;
  Cx cx;

  static void add(Parts &to, const Parts &more) { to.insert(to.end(), more.begin(), more.end()); }
  static EncodedPart part(const TemplateArg &a) { return {{}, a}; }
  EncodedPart part(std::string_view text) {
    return {u.arena.save(text), {}};
  }
  EncodedPart name(const Identifier *id) { return part(std::to_string(id->name.size()) + std::string(id->name)); }
  Parts fail() {
    has_failed = true;
    return {};
  }
  Parts operation(std::string_view code, const Parts &a, const Parts &b = {}) {
    Parts all{part(code)};
    add(all, a), add(all, b);
    return all;
  }
  // Calls `fn` for each element of the packs in the pattern, and whether that stands for more of them.
  template <class F> void forEachElement(const ArgTree &pattern, F fn);

  Parts type(const TypeTree &t);
  Parts constant(const ExprTree &e);
  void list(Parts &to, std::span<ExprTree *const> elements);
  void arguments(Parts &to, std::span<const ArgTree> args);
  Parts construct(const ExprTree &e, std::span<ExprTree *const> elements, bool is_list);
  Parts query(const ExprTree &e);
  Parts packSize(const NameTree &n);
  Parts functionParam(const Variable &v, unsigned quals);
  Parts requirements(const RequiresTree &r);
  Parts requirement(const Requirement &r);
  Parts fold(const ExprTree &e);
  Parts trait(const ExprTree &e);
  Parts lastName(const NameTree &n);
  Parts castType(const TypeTree &t);
  Parts scopeName(const TemplateArg &a);
  bool isDependent(const ExprTree &e);
  NodeId operand(const Cx &known, const ExprTree &e);
  const Decl *resolve(const ExprTree &e);
  const Decl *declOf(const NameTree &n, bool &is_overloaded);
  const Decl *currentMember(const NameTree &n);
  const Template *templateOf(const NameTree &n);
  Parts plainName(const NameTree &n);
  Parts unresolvedName(const NameTree &n);
  Parts named(const ExprTree &e);
  Parts allocation(const Allocation &a);
  bool isParenthesized(const ExprTree &callee, const Parts &encoded);

public:
  // Something has no encoding.
  bool has_failed = false;

  Encoder(Unit &u, const Cx &cx) : u(u), cx(cx) {}
  Parts expression(const ExprTree &e);
  void argument(Parts &to, const TemplateArg &a);
  bool valueArgument(Parts &to, const ExprTree &e);
  Parts typeConstraint(const NameTree &n);
};
} // namespace

std::vector<EncodedPart> Encoder::type(const TypeTree &t) {
  const QualType type = u.type_trees.of(cx, t);
  return type ? Parts{part(TemplateArg::ofType(type))} : fail();
}

// The type of a cast. clang leaves references out; empty parts keep the types apart.
std::vector<EncodedPart> Encoder::castType(const TypeTree &t) {
  const QualType type = u.type_trees.of(cx, t);
  if (!type)
    return fail();
  if (!type->isReference())
    return {part(TemplateArg::ofType(type))};
  Parts all(type->isLValueReference() ? 1 : 2, part(""));
  all.push_back(part(TemplateArg::ofType(type.element())));
  return all;
}

template <class F> void Encoder::forEachElement(const ArgTree &pattern, F fn) {
  Templates::PackShape shape;
  // With some elements known and others not, there is nothing that says which belong together.
  if (!u.templates.shapeOf(cx, pattern, shape, 0) ||
      (shape.is_open && shape.has_known && !(shape.expansions.size() == 1 && shape.expansions[0]))) {
    fail();
    return;
  }
  const int32_t outer = cx.pack_index;
  const size_t count = shape.is_open ? 1 : shape.expansions.size();
  for (size_t i = 0; i != count && !has_failed; ++i) {
    cx.pack_index = shape.is_open ? -1 : int32_t(i);
    fn(shape.is_open || shape.expansions[i]);
  }
  cx.pack_index = outer;
}

static ArgTree patternOf(ExprTree *e) {
  ArgTree a;
  a.value = e;
  return a;
}

// A literal.
std::vector<EncodedPart> Encoder::constant(const ExprTree &e) {
  const NodeId value = u.exprs.check(cx, e);
  if (value == Bad)
    return fail();
  const Node &n = cx.node(value);
  if (n.is(NodeKind::String)) {
    const std::span<const uint8_t> bytes = cx.body().strings[uint32_t(n.a)].bytes;
    Parts all{part("L"), part(TemplateArg::ofType(n.type)), part("E")};
    all.back().means = u.lookup.special('"' + std::string(bytes.begin(), bytes.end()));
    return all;
  }
  if (n.type->kind == TypeKind::NullPtr)
    return {part("LDnE")};
  if (!n.is(NodeKind::IntConst) && !n.is(NodeKind::FloatConst))
    return fail();
  return {part(TemplateArg::ofInteger(n.type, __int128(n.int_value)))};
}

void Encoder::list(Parts &to, std::span<ExprTree *const> elements) {
  for (const ExprTree *e : elements)
    if (e->kind == ExprKind::Expansion)
      forEachElement(patternOf(e->a()), [&](bool is_pack) {
        if (is_pack)
          to.push_back(part("sp"));
        add(to, expression(*e->a()));
      });
    else
      add(to, expression(*e));
}

void Encoder::argument(Parts &to, const TemplateArg &a) {
  const bool is_value = a.kind == TemplateArg::Tokens;
  if (is_value)
    to.push_back(part(a.is_expansion ? "Xsp" : "X"));
  to.push_back(part(a));
  if (is_value)
    to.push_back(part("E"));
}

// Adds the template argument f<1 + 2> as it is written, not its value. Returns false if the expression has no encoding.
bool Encoder::valueArgument(Parts &to, const ExprTree &e) {
  const Parts value = expression(e);
  if (std::exchange(has_failed, false) || value.empty())
    return false;
  const EncodedPart &first = value[0];
  const bool is_name = first.arg.kind == TemplateArg::Address && first.arg.type->isReference();
  const bool is_literal = first.arg.kind == TemplateArg::Integer || first.text.starts_with("L");
  const bool is_primary = is_name || is_literal;
  to.push_back(part(is_primary ? "" : "X"));
  add(to, value);
  to.push_back(part(is_primary ? "" : "E"));
  return true;
}

void Encoder::arguments(Parts &to, std::span<const ArgTree> trees) {
  to.push_back(part("I"));
  for (const ArgTree &tree : trees) {
    ArgList args;
    Attempt attempt(cx);
    if (u.templates.argsOf(attempt.cx, {&tree, 1}, args) && attempt.keep()) {
      if (tree.value && args.size() == 1 && args[0].kind == TemplateArg::Integer && !has_failed &&
          valueArgument(to, *tree.value))
        continue;
      for (const TemplateArg &a : args)
        argument(to, a);
    } else if (tree.value) {
      // An overloaded function or a list, which is nothing without a parameter.
      to.push_back(part(tree.is_expansion ? "Xsp" : "X"));
      add(to, expression(*tree.value));
      to.push_back(part("E"));
    } else {
      fail();
    }
  }
  to.push_back(part("E"));
}

// T(...) or T{...}
std::vector<EncodedPart> Encoder::construct(const ExprTree &e, std::span<ExprTree *const> elements, bool is_list) {
  const bool is_single = !is_list && elements.size() == 1 && elements[0]->kind != ExprKind::Expansion;
  Parts all = operation(is_list ? "tl" : "cv", is_single ? castType(*e.type) : type(*e.type));
  if (!is_list && !is_single)
    all.push_back(part("_"));
  list(all, elements);
  if (!is_single)
    all.push_back(part("E"));
  return all;
}

// sizeof, alignof, typeid and noexcept
std::vector<EncodedPart> Encoder::query(const ExprTree &e) {
  const bool is_sizeof = e.op == Tok::Sizeof, is_typeid = e.op == Tok::Typeid;
  // __alignof__ and __alignof: u11__alignof__ with a template argument.
  const bool is_gnu = e.op == Tok::Alignof && cx.base[e.extent.first].ident->name.starts_with("__");
  auto gnu_alignof = [&](const Parts &operand, bool is_primary) {
    return is_primary ? operation("u11__alignof__", operand, {part("E")})
                      : operation("u11__alignof__X", operand, {part("EE")});
  };
  if (!e.type && (is_sizeof || e.op == Tok::Alignof) && !Expressions::isDependent(cx, e.mask))
    return constant(e);
  if (is_gnu && !e.type) {
    const Parts operand = expression(*e.a());
    return gnu_alignof(operand, operand.size() &&
                                    (operand[0].arg.kind == TemplateArg::Integer || operand[0].text.starts_with("L")));
  }
  if (!e.type)
    return operation(is_sizeof ? "sz" : is_typeid ? "te" : e.op == Tok::Alignof ? "az" : "nx", expression(*e.a()));
  QualType t = u.type_trees.of(cx, *e.type);
  if (!t)
    return fail();
  if (t->is_dependent && is_gnu)
    return gnu_alignof({part(TemplateArg::ofType(t))}, true);
  if (t->is_dependent || is_typeid)
    return {part(is_sizeof ? "st" : is_typeid ? "ti" : "at"), part(TemplateArg::ofType(t))};
  t = t->isReference() ? t.element() : t;
  if (!u.nodes.requireComplete(cx, t, 0))
    return fail();
  return {part(TemplateArg::ofInteger(u.types.sizeType(), is_sizeof ? sizeOf(t) : alignOf(t)))};
}

static std::string indexText(uint32_t index) { return (index ? std::to_string(index - 1) : "") + '_'; }

// sizeof...(n)
std::vector<EncodedPart> Encoder::packSize(const NameTree &n) {
  ArgTree pattern;
  pattern.tmpl = const_cast<NameTree *>(&n);
  Templates::PackShape shape;
  if (!n.symbol || !u.templates.shapeOf(cx, pattern, shape, 0))
    return fail();
  const bool is_known = !shape.is_open && std::ranges::none_of(shape.expansions, [](bool b) { return b; });
  // The arguments of an alias or of the class around a member template.
  if (const Env *const env = u.lookup.envOf(cx.env, *n.symbol); env && env->kind == Env::Args && !env->is_open &&
                                                                n.symbol->slot < env->args.size() &&
                                                                env->args[n.symbol->slot].kind == TemplateArg::Pack) {
    const std::span<const TemplateArg> elements = env->args[n.symbol->slot].elements();
    Parts all{part(is_known ? "sZT" + indexText(n.symbol->slot) : "sP")};
    // clang leaves a known size out; empty parts keep the expressions apart.
    if (is_known)
      return all.insert(all.end(), elements.size(), part("")), all;
    for (const TemplateArg &a : elements)
      argument(all, a);
    all.push_back(part("E"));
    return all;
  }
  if (is_known)
    return {part(TemplateArg::ofInteger(u.types.sizeType(), shape.expansions.size()))};
  if (!shape.is_open && shape.expansions.size() != 1)
    return fail();
  if (n.symbol->kind == SymbolKind::Variable) {
    bool is_overloaded = false;
    const Decl *d = declOf(n, is_overloaded);
    return d && d->kind == DeclKind::Variable ? operation("sZ", functionParam(*as<Variable>(d), 0)) : fail();
  }
  TemplateArg a;
  Cx any = cx.withPack(-1);
  if (!u.templates.argOfParam(any, *n.symbol, a))
    return fail();
  if (a.kind == TemplateArg::Tokens && a.param)
    return {part("sZ"), part(a)};
  // The name of the parameter, which nothing refers to later.
  if (a.kind == TemplateArg::Type && a.type->kind == TypeKind::TemplateParam)
    return {part("sZT" + indexText(a.type->count))};
  return fail();
}

std::vector<EncodedPart> Encoder::functionParam(const Variable &v, unsigned quals) {
  std::string text = quals & QualType::Volatile ? "V" : "";
  text += quals & QualType::Const ? "K" : "";
  EncodedPart e = part(text + indexText(v.local_number));
  e.is_param = true, e.list_depth = int(v.list_depth);
  return {e};
}

// requires (parameters) { ... }
std::vector<EncodedPart> Encoder::requirements(const RequiresTree &r) {
  std::vector<const Var *> params;
  const Cx outer = cx;
  Cx inner;
  if (!u.templates.enterRequires(outer, r, 0, inner, params))
    return fail();
  cx = inner;
  Parts all{part(r.has_params ? "rQ" : "rq")};
  if (r.has_params)
    all.back().list = EncodedPart::List::Open;
  for (const Var *p : params)
    all.push_back(part(TemplateArg::ofType(p->type.unqualified())));
  if (r.has_params) {
    all.push_back(part(params.empty() ? "v_" : "_"));
    all.back().list = EncodedPart::List::Suffix;
  }
  for (const Requirement &q : r.requirements)
    if (!has_failed)
      add(all, requirement(q));
  cx = outer;
  all.push_back(part("E"));
  if (r.has_params)
    all.back().list = EncodedPart::List::Close;
  return all;
}

std::vector<EncodedPart> Encoder::requirement(const Requirement &r) {
  if (r.kind == Requirement::Type)
    return operation("T", type(*r.type));
  Parts all = operation(r.kind == Requirement::Nested ? "Q" : "X", expression(*r.value));
  if (r.is_noexcept)
    all.push_back(part("N"));
  if (r.constraint)
    all.push_back(part("R")), add(all, typeConstraint(*r.constraint));
  return all;
}

// The name of a concept, perhaps with arguments.
std::vector<EncodedPart> Encoder::typeConstraint(const NameTree &n) {
  ArgList args;
  const Tmpl *t = u.templates.conceptOf(cx, n, args);
  if (!t)
    return fail();
  return {part(n.has_args ? TemplateArg::ofType(u.types.templateId(t, args)) : TemplateArg::ofTemplate(t))};
}

// Elements that are known are written out. What is not remains a fold expression, whose initial value is the result so
// far.
std::vector<EncodedPart> Encoder::fold(const ExprTree &e) {
  Parts result = e.b() ? expression(*e.b()) : Parts();
  std::vector<std::pair<Parts, bool>> elements;
  forEachElement(patternOf(e.a()), [&](bool is_pack) { elements.push_back({expression(*e.a()), is_pack}); });
  if (!e.is_left)
    std::ranges::reverse(elements);
  for (const auto &[element, is_pack] : elements) {
    Parts all;
    if (is_pack)
      all.push_back(part(result.empty() ? (e.is_left ? "fl" : "fr") : e.is_left ? "fL" : "fR"));
    if (is_pack || !result.empty())
      all.push_back(part(operatorCode(e.op, false)));
    add(all, e.is_left ? result : element), add(all, e.is_left ? element : result);
    result = std::move(all);
  }
  if (!result.empty() || has_failed)
    return result;
  if (e.op != Tok::AmpAmp && e.op != Tok::PipePipe && e.op != Tok::Comma)
    return fail();
  return {part(e.op == Tok::Comma ? "cvv_E" : e.op == Tok::AmpAmp ? "Lb1E" : "Lb0E")};
}

// __is_same(T, U)
std::vector<EncodedPart> Encoder::trait(const ExprTree &e) {
  Parts all{part("u"), name(cx.base[e.extent.first].ident)};
  for (const ArgTree &a : e.types()) {
    auto add_type = [&](bool is_pack) {
      const QualType t = a.type ? u.type_trees.of(cx, *a.type) : QualType();
      if (!t)
        fail();
      else
        all.push_back(part(TemplateArg::ofType(is_pack ? u.types.packExpansion(t) : t)));
    };
    if (a.is_expansion)
      forEachElement(a, add_type);
    else
      add_type(false);
  }
  all.push_back(part("E"));
  return all;
}

// Without what is before it.
std::vector<EncodedPart> Encoder::lastName(const NameTree &n) {
  Parts all;
  if (n.function_kind == FunctionKind::Operator)
    all = {part("on"), part(operatorCode(n.op, false, n.is_array_operator))};
  else if (n.function_kind == FunctionKind::Plain && n.id)
    all = {name(n.id)};
  else if (n.function_kind == FunctionKind::Destructor && n.type()) {
    // A <simple-id>, or an <unresolved-type> if it is a parameter.
    const NameTree *const of = n.type()->kind == TypeTreeKind::Name ? n.type()->name : nullptr;
    return operation("dn",
                     of && of->symbol && of->symbol->kind != SymbolKind::TypeParam ? lastName(*of) : type(*n.type()));
  } else
    return fail();
  if (n.has_args)
    arguments(all, n.args());
  return all;
}

// The type that the argument for an alias template puts in front of "::". It has the arguments that are written.
std::vector<EncodedPart> Encoder::scopeName(const TemplateArg &a) {
  const TypeKind kind = a.kind == TemplateArg::Type ? a.type->kind : TypeKind::Void;
  if (kind != TypeKind::TemplateId && kind != TypeKind::DependentName)
    return {part(a)};
  const Identifier *id = kind == TypeKind::TemplateId ? a.type->decl->name : a.type->name;
  if (!id)
    return {part(a)};
  Parts all{name(id)};
  if (kind == TypeKind::DependentName && a.type->args.empty())
    return all;
  all.push_back(part("I"));
  for (const TemplateArg &e : a.type->args)
    if (!e.is_defaulted)
      argument(all, e);
  all.push_back(part("E"));
  return all;
}

// Of a list with known and unknown arguments, as those of an alias template, the expression may use only known ones.
bool Encoder::isDependent(const ExprTree &e) {
  if (!Expressions::isDependent(cx, e.mask))
    return false;
  bool is_dependent = e.mask & UsesFrame;
  NameWalker walker;
  walker.name = [&](const NameTree &n) {
    const Symbol *const s = n.symbol;
    if (!s || !Expressions::isDependent(cx, n.mask))
      return;
    TemplateArg a;
    if (s->kind == SymbolKind::TypeParam || s->kind == SymbolKind::ValueParam)
      is_dependent |=
          !u.templates.argOfParam(cx, *s, a) || a.kind == TemplateArg::Tokens || (a.type && a.type->is_dependent);
    else
      is_dependent |= !n.has_args || u.lookup.envOf(cx.env, *s);
  };
  walker.walk(&e);
  return is_dependent;
}

// Checks an operand of a call in `known`, where no parameter is open. Returns an Opaque if only the value depends on
// parameters, as that of sizeof(T), and Bad if the type does or is not known to be independent.
NodeId Encoder::operand(const Cx &known, const ExprTree &e) {
  if (!isDependent(e))
    return u.exprs.check(known, e);
  const SourceLoc loc = cx.loc(e.extent);
  QualType type;
  switch (e.kind) {
  case ExprKind::Paren:
    return operand(known, *e.a());
  case ExprKind::Query:
    if (e.op != Tok::Typeid)
      type = e.op == Tok::Noexcept ? u.types.get(TypeKind::Bool) : u.types.sizeType();
    break;
  case ExprKind::PackSize:
    type = u.types.sizeType();
    break;
  case ExprKind::Name: {
    TemplateArg a;
    const Symbol *const s = e.name->isQualified() ? nullptr : e.name->symbol;
    if (s && s->kind == SymbolKind::ValueParam && u.templates.argOfParam(cx, *s, a) && a.kind == TemplateArg::Tokens &&
        a.type && !a.type->is_dependent && a.type->isScalar())
      type = a.type;
    break;
  }
  case ExprKind::Cast:
  case ExprKind::NamedCast:
  case ExprKind::Construct:
    if (e.type && !Expressions::isDependent(cx, e.type->mask))
      type = u.type_trees.of(cx, *e.type);
    type = type && type->isScalar() ? type : QualType();
    break;
  case ExprKind::Unary: {
    const NodeId a = operand(known, *e.a());
    return a == Bad ? Bad : u.operators.unaryCXX(known, e.op, a, loc);
  }
  case ExprKind::Binary: {
    if (e.op == Tok::Comma || e.op == Tok::DotStar || e.op == Tok::ArrowStar)
      break;
    const NodeId a = operand(known, *e.a()), b = a == Bad ? Bad : operand(known, *e.b());
    return b == Bad ? Bad : u.operators.binaryOperator(known, e.op, a, b, loc);
  }
  default:
    break;
  }
  return type ? u.nodes.opaque(known, type, loc) : Bad;
}

// The function that a call calls, or the variable that has the name; null if that depends on parameters.
const Decl *Encoder::resolve(const ExprTree &e) {
  const bool is_dependent = isDependent(e);
  if (is_dependent && (e.kind != ExprKind::Call || isDependent(*e.a())))
    return nullptr;
  const Attempt attempt(cx);
  Cx known = attempt.cx;
  if (cx.env) {
    Env *env = u.arena.create<Env>(*cx.env);
    env->open = 0, known.env = env;
  }
  NodeId value = Bad;
  if (is_dependent) {
    const NodeId callee = u.exprs.check(known, *e.a());
    SmallVector<NodeId> args;
    for (const ExprTree *a : e.list())
      if (args.push_back(operand(known, *a)); args.back() == Bad)
        return nullptr;
    if (callee != Bad)
      value = u.operators.callCXX(known, callee, args, cx.loc(e.extent));
  } else {
    value = u.exprs.check(known, e);
  }
  if (value == Bad)
    return nullptr;
  Node n = cx.node(value);
  while (n.is(NodeKind::Deref) || n.is(NodeKind::Load) || n.is(NodeKind::Decay) || n.is(NodeKind::Call))
    n = cx.node(n.a);
  return n.is(NodeKind::DeclRef) || n.is(NodeKind::VirtualCallee) ? n.decl : nullptr;
}

// What a name finds in a scope that depends on nothing, or a parameter of a function.
const Decl *Encoder::declOf(const NameTree &n, bool &is_overloaded) {
  if (n.symbol && n.symbol->is_local) {
    const Decl *d = targetOf(u.lookup.entityOf(cx, *n.symbol));
    // The only element stands for those that are not known yet.
    if (d && d->kind == DeclKind::Pack && as<PackDecl>(d)->elements.size() == 1)
      d = as<PackDecl>(d)->elements[0];
    return d;
  }
  Lookup::Found found;
  if ((!n.symbol && !n.isQualified()) || !u.lookup.find(cx, n, found, /*may_be_missing=*/true) || found.empty())
    return nullptr;
  is_overloaded = found.size() > 1;
  return targetOf(found[0]);
}

// Returns the static member or enumerator that `n`, e.g. S::ok, names in the current instantiation S: a member of S or
// of a base that is not dependent. Returns null for overloaded functions, and if a dependent base can have the member.
const Decl *Encoder::currentMember(const NameTree &n) {
  const NameTree *const s = n.scope();
  if (n.has_args || !s || !s->symbol || s->isQualified())
    return nullptr;
  // Skip the lookup for names of other templates. A class member can be an alias of the class.
  bool may_be_current = s->symbol->is_injected || (s->symbol->scope && s->symbol->scope->kind == Scope::Class);
  for (const Env *env = cx.env; env && !may_be_current; env = env->outer)
    may_be_current = env->kind == Env::OfClass && env->cls->is_open && env->cls->tmpl && env->cls->tmpl->tree &&
                     env->cls->tmpl->tree->symbol == s->symbol;
  if (!may_be_current)
    return nullptr;
  const Attempt attempt(cx);
  Class *c = nullptr;
  Lookup::Found found;
  if (!u.lookup.find(attempt.cx, n, found, /*may_be_missing=*/true, &c) || !c || !c->is_open || found.size() != 1)
    return nullptr;
  const Decl *d = targetOf(found[0]);
  if (Templates::classAround(d->scope) != c && u.lookup.hasOpenBase(*c))
    return nullptr;
  return d->kind == DeclKind::Variable || d->kind == DeclKind::EnumConstant ||
                 (d->kind == DeclKind::Function && as<Fn>(d)->is_static_member)
             ? d
             : nullptr;
}

// The template before "<" that is the same whatever path finds it. For functions, the path counts.
const Template *Encoder::templateOf(const NameTree &n) {
  const Decl *const d = n.has_args && n.symbol ? targetOf(u.lookup.entityOf(cx, *n.symbol, n.in())) : nullptr;
  if (d && n.symbol->is_injected) {
    const Template *own = as<Class>(d)->tmpl;
    return own && own->primary ? own->primary : own;
  }
  const auto *t = d && d->kind == DeclKind::Template ? as<Template>(d) : nullptr;
  return t && t->template_kind != Template::Function ? t : nullptr;
}

// A parameter, or nothing if the name is that of something else.
std::vector<EncodedPart> Encoder::plainName(const NameTree &n) {
  const Symbol *const s = n.isQualified() ? nullptr : n.symbol;
  if (!s)
    return {};
  if (s->kind == SymbolKind::ValueParam) {
    TemplateArg a;
    return u.templates.argOfParam(cx, *s, a) ? Parts{part(a)} : fail();
  }
  if (s->kind != SymbolKind::Variable || !s->is_local)
    return {};
  bool is_overloaded = false;
  const Decl *d = declOf(n, is_overloaded);
  if (!d || d->kind == DeclKind::Pack)
    return fail();
  if (d->kind == DeclKind::Variable && as<Variable>(d)->is_parameter)
    return functionParam(*as<Variable>(d), d->type.quals());
  return {};
}

// A name that only an instance finds, with what is before it.
std::vector<EncodedPart> Encoder::unresolvedName(const NameTree &n) {
  std::vector<const NameTree *> scopes;
  for (const NameTree *s = n.scope(); s; s = s->scope())
    scopes.push_back(s);
  std::ranges::reverse(scopes);
  const NameTree &first = scopes.empty() ? n : *scopes[0];
  Parts all, own_type, qualifiers;
  if (first.scope_type())
    own_type = type(*first.scope_type());
  for (const NameTree *s : scopes) {
    // The first one can be a parameter.
    if (s == &first && s->has_args && s->symbol && s->symbol->kind == SymbolKind::TemplateParam) {
      const QualType specialization = u.type_trees.ofName(cx, *s);
      if (!specialization)
        return fail();
      own_type = {part(TemplateArg::ofType(specialization))};
      continue;
    }
    if (TemplateArg a; s == &first && !s->isQualified() && s->symbol && s->symbol->kind == SymbolKind::TypeParam) {
      if (!u.templates.argOfParam(cx, *s->symbol, a))
        return fail();
      // clang ends the name of a template's specialization twice, as if it was in a scope.
      const Parts scope = scopeName(a);
      add(scope[0].arg.kind == TemplateArg::None ? qualifiers : own_type, scope);
      continue;
    }
    const size_t end = qualifiers.size() + 1;
    add(qualifiers, lastName(*s));
    if (const Template *t = templateOf(*s))
      for (size_t i = 0; i != end && i < qualifiers.size(); ++i)
        qualifiers[i].means = t;
  }
  if (first.is_global)
    all.push_back(part("gs"));
  if (!qualifiers.empty() || !own_type.empty())
    all.push_back(part(!own_type.empty() && !qualifiers.empty() ? "srN" : "sr"));
  add(all, own_type), add(all, qualifiers);
  if (!qualifiers.empty())
    all.push_back(part("E"));
  const size_t end = all.size() + 1;
  add(all, lastName(n));
  if (const Template *t = templateOf(n))
    for (size_t i = 0; i != end && i < all.size(); ++i)
      all[i].means = t;
  return all;
}

// The name `e`, or that of what the call `e` calls, with what is before it.
std::vector<EncodedPart> Encoder::named(const ExprTree &e) {
  const bool is_call = e.kind == ExprKind::Call;
  const NameTree &n = is_call ? *e.a()->name : *e.name;
  if (Parts known = plainName(n); !known.empty() || has_failed)
    return known;
  // using B<T>::x;
  const Symbol *const import = !n.isQualified() && n.symbol && n.symbol->kind == SymbolKind::Using ? n.symbol : nullptr;
  bool is_dependent = (n.scope() && Expressions::isDependent(cx, n.scope()->mask)) ||
                      (n.scope_type() && Expressions::isDependent(cx, n.scope_type()->mask)) ||
                      (import && !import->target() && import->tree &&
                       Expressions::isDependent(cx, as<UsingTree>(import->tree)->target->mask));
  bool is_overloaded = false;
  Decl *d = const_cast<Decl *>(is_dependent ? currentMember(n) : declOf(n, is_overloaded));
  is_dependent &= !d;
  // The types of arguments can find other functions. Objects are the same for all arguments.
  const bool is_object = d && (d->kind == DeclKind::Variable || d->kind == DeclKind::Field ||
                               (d->kind == DeclKind::Template && as<Template>(d)->template_kind == Template::Variable));
  const bool is_known = d && d->kind == DeclKind::Function && (n.isQualified() || as<Fn>(d)->parent);
  // The value of a concept says nothing, and a class in its arguments can be incomplete: the value would stay.
  const bool is_concept = d && d->kind == DeclKind::Template && as<Template>(d)->template_kind == Template::Concept;
  if (is_concept)
    d = nullptr;
  else if (!is_dependent &&
           (n.has_args || is_overloaded || (is_call && !is_object && !is_known && (d || !n.isQualified()))))
    d = const_cast<Decl *>(resolve(is_call && is_object ? *e.a() : e));
  // Something that depends on nothing: the declaration itself.
  if (d) {
    if (d->kind == DeclKind::Value)
      return {part(as<ValueDecl>(d)->arg)};
    if (d->kind == DeclKind::EnumConstant)
      return {part(TemplateArg::ofInteger(d->type, as<EnumConstant>(d)->value))};
    const bool is_function = d->kind == DeclKind::Function && u.decls.typed(as<Fn>(*d));
    const bool is_method = is_function && as<Fn>(*d).parent && !as<Fn>(*d).is_static_member;
    if ((is_method || d->kind == DeclKind::Field) && u.operators.thisTypeIn(cx)) {
      Parts member{part("dtdefpT")};
      add(member, lastName(n));
      return member;
    }
    if (is_function || d->kind == DeclKind::Field || (d->kind == DeclKind::Variable && u.decls.typed(as<Var>(*d)))) {
      TemplateArg a;
      a.kind = TemplateArg::Address, a.type = u.types.referenceTo(d->type, false), a.decl = d;
      return {part(a)};
    }
  }
  if (!is_dependent && n.id && n.id->name == "__null")
    return {part(TemplateArg::ofInteger(u.types.get(TypeKind::Long), 0))};
  if (is_call && !is_dependent && n.id && n.id->name.starts_with("__builtin_"))
    return {part("L_Z"), name(n.id), part("E")};
  return unresolvedName(n);
}

// new T(...)
std::vector<EncodedPart> Encoder::allocation(const Allocation &a) {
  Parts all{part(std::string(a.is_global ? "gs" : "") + (a.is_array ? "na" : "nw"))};
  list(all, a.placement);
  all.push_back(part("_"));
  // clang leaves the first bound of an array out.
  TypeTree array;
  array.kind = TypeTreeKind::Array, array.mask = a.type->mask | (a.count ? a.count->mask : 0);
  array.extent = a.type->extent, array.element = a.type, array.value = a.count;
  add(all, type(a.is_array ? array : *a.type));
  if (a.has_init) {
    all.push_back(part(a.is_list ? "il" : "pi"));
    list(all, a.is_list ? a.init[0]->list() : ShortSpan<ExprTree *const>(a.init));
  }
  all.push_back(part("E"));
  return all;
}

// (f)(x), where f is an overloaded function or a template, but no member: the types of arguments find no other one.
bool Encoder::isParenthesized(const ExprTree &callee, const Parts &encoded) {
  const ExprTree *e = &callee;
  while (e->kind == ExprKind::Paren)
    e = e->a();
  if (e == &callee || e->kind != ExprKind::Name || e->name->isQualified() || encoded.empty() ||
      encoded[0].arg.kind != TemplateArg::None)
    return false;
  bool is_overloaded = false;
  const Decl *const d = declOf(*e->name, is_overloaded);
  return d && (d->kind == DeclKind::Function || d->kind == DeclKind::Template) &&
         !(d->scope && d->scope->kind == DeclScope::Class);
}

std::vector<EncodedPart> Encoder::expression(const ExprTree &e) {
  if (has_failed)
    return {};
  switch (e.kind) {
  case ExprKind::Number:
  case ExprKind::Character:
  case ExprKind::String:
  case ExprKind::Bool:
  case ExprKind::Nullptr:
    return constant(e);
  case ExprKind::This:
    return {part("fpT")};
  case ExprKind::Name:
    return named(e);
  case ExprKind::Paren:
    return expression(*e.a());
  case ExprKind::Unary:
    if (e.op == Tok::Real || e.op == Tok::Imag)
      return fail();
    // clang does not tell ++x from x++ in names, but they are not the same.
    return operation(operatorCode(e.op, true), e.op == Tok::PlusPlus || e.op == Tok::MinusMinus
                                                   ? operation("", expression(*e.a()))
                                                   : expression(*e.a()));
  case ExprKind::Postfix:
    return operation(e.op == Tok::PlusPlus ? "pp" : "mm", expression(*e.a()));
  case ExprKind::Binary:
    return operation(e.op == Tok::DotStar ? "ds" : operatorCode(e.op, false), expression(*e.a()), expression(*e.b()));
  case ExprKind::Conditional: {
    if (!e.b())
      return fail();
    Parts all = operation("qu", expression(*e.a()), expression(*e.b()));
    add(all, expression(*e.c));
    return all;
  }
  case ExprKind::Call: {
    const Parts callee = e.a()->kind == ExprKind::Name ? named(e) : expression(*e.a());
    Parts all = operation(isParenthesized(*e.a(), callee) ? "cp" : "cl", callee);
    list(all, e.list());
    all.push_back(part("E"));
    return all;
  }
  case ExprKind::Subscript:
    return e.list().size() == 1 && e.list()[0]->kind != ExprKind::Expansion
               ? operation("ix", expression(*e.a()), expression(*e.list()[0]))
               : fail();
  case ExprKind::Member:
    return operation(e.op == Tok::Dot ? "dt" : "pt", expression(*e.a()), unresolvedName(*e.name));
  case ExprKind::Cast:
    return operation("cv", castType(*e.type), expression(*e.a()));
  case ExprKind::NamedCast:
    return operation(e.op == Tok::StaticCast    ? "sc"
                     : e.op == Tok::DynamicCast ? "dc"
                     : e.op == Tok::ConstCast   ? "cc"
                                                : "rc",
                     castType(*e.type), expression(*e.a()));
  case ExprKind::Construct:
    return construct(e, e.is_list ? e.list()[0]->list() : e.list(), e.is_list);
  case ExprKind::CompoundLiteral:
    return construct(e, e.a()->list(), true);
  case ExprKind::BracedList: {
    Parts all{part("il")};
    list(all, e.list());
    all.push_back(part("E"));
    return all;
  }
  case ExprKind::Designated: {
    Parts all = !e.b() ? operation("di", {name(e.word)})
                       : operation(e.c ? "dX" : "dx", expression(*e.b()), e.c ? expression(*e.c) : Parts());
    add(all, expression(*e.a()));
    return all;
  }
  case ExprKind::Query:
    return query(e);
  case ExprKind::Offsetof:
    return Expressions::isDependent(cx, e.mask) ? fail() : constant(e);
  case ExprKind::PackSize:
    return packSize(*e.name);
  case ExprKind::PackElement: {
    const int32_t outer = std::exchange(cx.pack_index, -1);
    const Parts pack = expression(*e.a());
    cx.pack_index = outer;
    return operation("sy", pack, expression(*e.b()));
  }
  case ExprKind::New:
    return allocation(*e.allocation);
  case ExprKind::Delete:
    return operation(std::string(e.is_global ? "gs" : "") + (e.is_array ? "da" : "dl"), expression(*e.a()));
  case ExprKind::Throw:
    return e.a() ? operation("tw", expression(*e.a())) : Parts{part("tr")};
  case ExprKind::Fold:
    return fold(e);
  case ExprKind::Requires:
    return requirements(*e.requirements);
  case ExprKind::Trait:
    return trait(e);
  default:
    // Lambdas, statement expressions, and what only C has.
    return fail();
  }
}

//===----------------------------------------------------------------------===//
// Canonical texts
//===----------------------------------------------------------------------===//

// Different arguments give different texts. The numbers of pointers never get into a name.
static void write(std::string &to, const void *p) { to += std::to_string(reinterpret_cast<uintptr_t>(p)) + ' '; }

static void write(std::string &to, const TemplateArg &a) {
  to += char('a' + a.kind);
  to += a.is_expansion ? '+' : ' ';
  if (a.type)
    write(to, a.type.raw()->canonical), to += std::to_string(a.type.quals()) + ' ';
  if (a.kind == TemplateArg::Pack) {
    for (const TemplateArg &e : a.elements())
      write(to, e);
    to += ')';
  } else if (a.kind == TemplateArg::Tokens) {
    write(to, a.text);
  } else {
    write(to, a.decl);
    to += std::to_string(uint64_t(a.value)) + ' ' + std::to_string(int64_t(a.value >> 64)) + ' ';
  }
}

// The identifier for the parts. `kind` tells expressions from the types that they give.
static Identifier *textOf(Unit &u, std::string_view kind, const std::vector<EncodedPart> &parts) {
  std::string text(kind);
  const void *last = nullptr;
  for (size_t i = 0; i != parts.size(); ++i) {
    const EncodedPart &p = parts[i];
    // `::a::X<T>::v` is equivalent to `a::X<T>::v`, where the template identifies the qualifier. Both are mangled as the
    // first one is spelled.
    if (p.text == "gs" && i + 2 < parts.size() && parts[i + 1].text.starts_with("sr") && parts[i + 2].means)
      continue;
    if (const void *before = std::exchange(last, p.means); last) {
      if (last != before)
        write(text, last);
    } else if (p.arg.kind != TemplateArg::None)
      write(text, p.arg);
    else
      text += (p.is_param ? "p" + std::to_string(p.list_depth) + ':' : "") + '"' + std::string(p.text) + '"';
  }
  Identifier *id = u.lookup.special(text);
  if (!id->tag) {
    auto *e = u.arena.create<EncodedText>();
    e->parts = u.arena.copy(std::span<const EncodedPart>(parts));
    id->tag = e;
  }
  return id;
}

TemplateArg Encoding::unknown(const Cx &cx, const Extent &extent, DepthMask mask) {
  // Its name has the place in the file, which is the same whatever includes that, and the arguments.
  const SourceLoc loc = cx.base ? cx.base[extent.first].loc : 0;
  const PresumedLoc place = u.diags.sources.presumed(loc);
  uint64_t hash = 0xcbf29ce484222325;
  for (char c : place.file.substr(place.file.rfind('/') + 1))
    hash = (hash ^ uint8_t(c)) * 0x100000001b3;
  const std::string name = "unknown_" + std::to_string(hash) + '_' + std::to_string(place.line) + '_' +
                           std::to_string(place.column) +
                           (cx.pack_index < 0 ? "" : '_' + std::to_string(cx.pack_index));
  Encoder encoder(u, cx);
  std::vector<EncodedPart> parts{{u.arena.save("u" + std::to_string(name.size()) + name), {}}};
  for (const Env *env = cx.env; env; env = env->outer)
    if (env->kind == Env::Args && (mask & listAt(env->depth)))
      for (const TemplateArg &a : env->args)
        encoder.argument(parts, a);
  parts.push_back({"E", {}});
  TemplateArg a;
  a.kind = TemplateArg::Tokens;
  a.text = textOf(u, "?" + std::to_string(loc), parts);
  a.param = 0;
  return a;
}

// Encodes an expression in a Cx for operands that are not evaluated. False if something has no encoding.
static bool encode(Unit &u, const Cx &outer, const ExprTree &e, std::vector<EncodedPart> &out) {
  Errors quiet(u);
  Scratch scratch;
  Cx cx = outer.unevaluated();
  cx.errors = &quiet, cx.state = &scratch.state, cx.is_encoded = true;
  // The parameters of the function around keep their numbers.
  scratch.state.function = outer.state ? outer.function() : nullptr;
  Encoder encoder(u, cx);
  const size_t num_instances = u.instances.size();
  out = encoder.expression(e);
  // To write a name down is no reason to complete an instance.
  for (; u.instances.size() > num_instances; u.instances.pop())
    u.instances.back()->is_named_in = false;
  return !encoder.has_failed && !quiet.has_failed;
}

TemplateArg Encoding::of(const Cx &cx, const ExprTree &tree) {
  const ExprTree *e = &tree;
  while (e->kind == ExprKind::Paren)
    e = e->a();
  TemplateArg a;
  // Only the name of a parameter.
  if (const NameTree *n = e->kind == ExprKind::Name && !e->name->isQualified() ? e->name : nullptr;
      n && n->symbol && n->symbol->kind == SymbolKind::ValueParam && u.templates.argOfParam(cx, *n->symbol, a))
    return a;
  std::vector<EncodedPart> parts;
  if (!encode(u, cx, *e, parts))
    return unknown(cx, e->extent, e->mask);
  a = {};
  a.kind = TemplateArg::Tokens;
  a.text = textOf(u, "=", parts);
  a.param = 0;
  return a;
}

QualType Encoding::typeOf(const Cx &cx, const TypeTree &t) {
  std::vector<EncodedPart> parts;
  std::string kind = "t" + std::to_string(int(t.kind)) + (t.is_unqualified ? "u" : "");
  auto opaque = [&](const Extent &extent, DepthMask mask) {
    const Identifier *const value = unknown(cx, extent, mask).text;
    Identifier *const text = u.lookup.special(kind + std::string(value->name));
    text->tag = value->tag;
    return u.types.dependentTokens(text);
  };
  if (t.kind == TypeTreeKind::Transform || t.kind == TypeTreeKind::TypeofType || t.kind == TypeTreeKind::Atomic) {
    const QualType element = u.type_trees.of(cx, *t.element);
    if (!element)
      return {};
    // typeof(T) is T.
    if (t.kind == TypeTreeKind::TypeofType && !t.is_unqualified)
      return element;
    const std::string_view name = textOf(cx.base[t.extent.first]);
    parts = {{u.arena.save("u" + std::to_string(name.size()) + std::string(name) + "I"), {}},
             {{}, TemplateArg::ofType(element)},
             {"E", {}}};
    if (t.kind == TypeTreeKind::Atomic)
      parts = {{"U7_Atomic", {}}, {{}, TemplateArg::ofType(element)}};
  } else if (t.kind == TypeTreeKind::PackElement) {
    Errors quiet(u);
    Cx pattern = cx.withPack(-1);
    pattern.errors = &quiet;
    const QualType element = u.type_trees.of(pattern, *t.element);
    if (!element || !encode(u, cx, *t.value, parts))
      return opaque(t.extent, t.mask);
    parts.insert(parts.begin(), {{"Dy", {}}, {{}, TemplateArg::ofType(element)}});
  } else {
    const bool is_parenthesized = t.value->kind == ExprKind::Paren;
    kind += is_parenthesized ? "(" : "";
    if (!encode(u, cx, *t.value, parts))
      return opaque(t.value->extent, t.value->mask);
    // The mangler does not see that decltype((x)) is no decltype(x).
    if (is_parenthesized && t.kind == TypeTreeKind::Decltype)
      parts.insert(parts.begin(), {"DT", {}}), parts.push_back({"E", {}});
  }
  return u.types.dependentTokens(textOf(u, kind, parts));
}

//===----------------------------------------------------------------------===//
// Constraints in names
//===----------------------------------------------------------------------===//

// Returns `env` with all template parameters open. In a Frame, the function parameters are replaced by those of the
// function template; other local declarations are still those of the instance.
const Env *Encoding::openOf(const Env *env) {
  if (!env)
    return nullptr;
  if (env->kind == Env::OfClass)
    if (const Class *open = openOf(*env->cls))
      return open->inner;
  Env own = *env;
  own.outer = openOf(env->outer), own.open = own.outer ? own.outer->open : 0;
  if (env->kind == Env::Args)
    own.is_open = true, own.open |= listAt(own.depth), own.args = u.templates.openArgs(env->args, own.outer);
  if (env->kind == Env::OfFrame && env->frame->function) {
    Fn &f = *env->frame->function;
    Tmpl *const t = f.instance && f.instance->from ? &u.templates.templateOf(*f.instance->from) : nullptr;
    if (Fn *const open = openOf(f, t).function; open && open != &f) {
      u.decls.makeParameters(*open);
      own.frame = u.arena.create<Frame>(*env->frame);
      own.frame->slots = u.arena.copy(std::span<Decl *const>(env->frame->slots));
      for (Decl *&d : own.frame->slots)
        if (const auto i = std::ranges::find(f.params, d);
            i != f.params.end() && f.params.size() == open->params.size())
          d = open->params[i - f.params.begin()];
    }
  }
  return &u.envs.emplace_back(own);
}

// Creates the closure type `c` of an instance once more with all template parameters around it open. Returns null if
// the lambda is not in an instance.
Class *Encoding::openClosure(const Class &c) {
  bool has_args = false;
  for (const Env *env = c.inner->outer; env; env = env->outer)
    has_args |= env->kind == Env::Args && !env->is_open;
  if (!has_args)
    return nullptr;
  Errors quiet(u);
  Scratch scratch;
  auto *open =
      as<Class>(u.decls.create(u.decls.contextOf(c, scratch.state, quiet), *c.tree, openOf(c.inner->outer), c.scope));
  open->is_lambda = open->is_being_defined = true;
  open->bases_known = State::Known, open->completed = State::InProgress;
  open->made_by_guide = open;
  return open;
}

Class *Encoding::openOf(Class &c) {
  if (c.is_open)
    return &c;
  if (c.is_lambda)
    return openClosure(c);
  if (c.is_local || !c.tree || (c.instance && c.instance->is_explicit_specialization))
    return nullptr;
  Class *const around = Templates::classAround(c.scope), *const open = around ? openOf(*around) : nullptr;
  if (!c.instance || !c.instance->from) {
    Decl *d = open && c.tree->symbol ? u.lookup.memberAt(*open, *c.tree->symbol) : nullptr;
    return d && d->kind == DeclKind::Record ? as<Class>(d) : nullptr;
  }
  const Instance &i = *c.instance;
  Tmpl &pattern = u.templates.templateOf(i.pattern ? *i.pattern : *i.from);
  if (!open)
    return &u.templates.openClass(pattern);
  // The same template in the open class.
  Decl *d = u.lookup.memberAt(*open, *u.templates.templateOf(*i.from).tree->symbol);
  if (!d || d->kind != DeclKind::Template)
    return nullptr;
  auto *t = as<Tmpl>(d);
  if (&pattern == i.from)
    return &u.templates.openClass(*t);
  u.templates.addPartials(*t);
  for (Tmpl *p : t->partials)
    if (p->tree == pattern.tree)
      return &u.templates.openClass(*p);
  return nullptr;
}

Encoding::OpenFunction Encoding::openOf(Fn &f, Tmpl *t) {
  OpenFunction result{&f, t};
  Class *around = Templates::classAround(f.scope);
  const Env *const env = t ? t->env : f.env;
  result.is_friend = !around && env && env->kind == Env::OfClass;
  if (result.is_friend)
    around = env->cls;
  result.around = around;
  if (Class *const open = around ? openOf(*around) : nullptr) {
    result.around = open;
    const Symbol *s = t ? t->tree->symbol : f.tree->symbol;
    Decl *d = nullptr;
    Errors quiet(u);
    Scratch scratch;
    if (result.is_friend)
      d = u.decls.create(u.decls.contextOf(f, scratch.state, quiet), t ? static_cast<DeclTree &>(*t->tree) : *f.tree,
                         open->inner, f.scope);
    else if (s)
      d = u.lookup.memberAt(*open, const_cast<Symbol &>(*s));
    result.function = nullptr;
    if (!d || d->kind != (t ? DeclKind::Template : DeclKind::Function))
      return result;
    if (t)
      result.tmpl = as<Tmpl>(d),
      result.function = u.decls.typed(*result.tmpl) ? as<Fn>(result.tmpl->function) : nullptr;
    else
      result.function = as<Fn>(d);
  }
  if (result.function && !u.decls.typed(*result.function))
    result.function = nullptr;
  return result;
}

// `f`: of the template `t` if that is not null.
void Encoding::encodeConstraints(Fn &f, Tmpl *t) {
  auto *c = u.arena.create<EncodedConstraints>();
  f.ownRare(u.arena).constraints = c;
  const bool is_closure = f.parent && f.parent->is_lambda;
  OpenFunction open = openOf(f, t);
  if (is_closure && !open.function)
    open.function = &f, open.tmpl = t;
  for (const Env *env = open.around && open.around->is_open ? open.around->inner : nullptr; env; env = env->outer)
    if (env->kind == Env::OfClass && env->cls->is_open && env->cls->tmpl)
      c->around = env->cls->tmpl;
  Fn *const own = open.function;
  if (!own)
    return;
  const Tmpl *const given = std::exchange(t, open.tmpl);
  Errors quiet(u);
  Scratch scratch;
  auto encoded = [&](const Cx &cx, const ExprTree &e) {
    std::vector<EncodedPart> parts;
    if (!encode(u, cx, e, parts))
      parts.clear();
    return EncodedText{u.arena.copy(std::span<const EncodedPart>(parts))};
  };
  Cx cx = u.decls.contextOf(*own, scratch.state, quiet);
  if (open.is_friend)
    cx.access_class = open.around;
  if (t) {
    // The mangled name of a lambda in an instance has the arguments in the parameter types, but not in the constraints.
    const TemplateParams written = is_closure ? given->params : t->params;
    const std::span<TemplateParam> params = u.arena.copy(written);
    for (size_t i = 0; i != params.size(); ++i)
      if (const NameTree *constraint = Templates::constraintOf(*t->tree->params[i]);
          constraint && (constraint->mask & (is_closure ? ~0u : UsesFrame))) {
        ArgList args;
        if (u.templates.conceptOf(cx.unevaluated(), *constraint, args))
          params[i].concept_args = u.arena.copy(std::span<const TemplateArg>(args));
      }
    c->params = params;
    if (const ExprTree *clause = t->tree->requires_clause)
      c->clause = encoded(cx, *clause);
  }
  if (const ExprTree *clause = Templates::clauseOf(*own))
    c->trailing_clause = encoded(cx, *clause);
}

void Encoding::constraintsOf(const Entity &entity) {
  for (const Decl *d = &entity; d; d = functionAround(*d)) {
    if (d->kind != DeclKind::Function)
      continue;
    auto *f = const_cast<Fn *>(as<Fn>(d));
    // The mangled name of the conversion function to a pointer has the requires-clause of the operator().
    if (f->function_kind == FunctionKind::Conversion && f->lambda_link() && !f->instance && !f->constraints())
      if (Function *const op = f->lambda_link()->lambda_link(); op && !op->instance) {
        constraintsOf(*op);
        f->ownRare(u.arena).constraints = op->constraints();
      }
    Tmpl *t = f->instance && f->instance->from ? &u.templates.templateOf(*f->instance->from) : nullptr;
    // The name of a specialized member does not have the constraint that chose it.
    if (!t && f->instance && f->instance->is_explicit_specialization)
      continue;
    if (t && !t->tree)
      t = nullptr;
    else if (t)
      f = as<Fn>(t->function);
    if (f && f->tree && !f->constraints() &&
        (Templates::clauseOf(*f) || (t && (t->has_requires_clause || t->has_constraint))))
      encodeConstraints(*f, t);
  }
}
} // namespace lamvil::front
