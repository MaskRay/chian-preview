//===- Encoding.cpp - Expressions that depend on template parameters ------===//
// Names of functions contain them in the form of the Itanium C++ ABI, section 5.1.6.
#include "HIR/Mangle.h"
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

namespace lamvil::hir {
// Reads an expression again and writes it as in names: the same for each declaration of a template.
class Encoder {
  using Parts = std::vector<EncodedPart>;
  Parser &p;
  const Token *const end;
  // Of the requires expressions around it, and the number of those that have a list of them.
  std::vector<std::pair<const Identifier *, uint32_t>> required_params{};
  uint32_t num_lists = 0;
  // Of a requires clause before the parameters of the function.
  const bool is_clause;

  static void add(Parts &to, const Parts &more) { to.insert(to.end(), more.begin(), more.end()); }
  static EncodedPart part(const TemplateArg &a) { return {{}, a}; }
  static EncodedPart part(QualType t) { return {{}, TemplateArg::ofType(t)}; }
  EncodedPart part(std::string_view text) {
    return {p.arena.save(text), {}};
  }
  EncodedPart name(const Identifier *id) { return part(std::to_string(id->name.size()) + std::string(id->name)); }
  Parts fail() {
    if (!p.failed())
      p.fail(p.t->loc, "an expression without an encoding");
    return {};
  }
  Parts operation(std::string_view code, const Parts &a, const Parts &b = {}) {
    Parts all{part(code)};
    add(all, a), add(all, b);
    return all;
  }
  const Decl *declOf(const Identifier *id);
  Parts constant();
  template <class F> void forEachElement(const Token *start, const Token *end, unsigned min_precedence, F f);
  bool list(Parts &to, Tok close);
  void arguments(Parts &to, const Template *of);
  Parts construct(QualType t);
  Parts typeOrValue(std::string_view type_code, std::string_view value_code);
  Parts packSize();
  Parts functionParam(const Variable &v, unsigned quals);
  Parts requiredParam(uint32_t depth, uint32_t index);
  Parts requirements();
  Parts requirement();
  bool hasPack(const Token *from, const Token *to);
  Parts parenthesized();
  Parts trait();
  Parts operatorName();
  Parts plainName();
  const Decl *resolve(const Token *start);
  Parts named();
  Parts primary();
  Parts postfix();
  Parts allocation();
  Parts unary();
  Parts cast();

public:
  Encoder(Parser &p, const Token *end, bool is_clause) : p(p), end(end), is_clause(is_clause) {}
  Parts expression(unsigned min_precedence);
  Parts typeConstraint();
};
} // namespace lamvil::hir

// What the name stands for in the scope of the expression; of a pack its only element, which depends on parameters.
const Decl *Encoder::declOf(const Identifier *id) {
  const bool outer = std::exchange(p.is_probing_names, true);
  const Decl *d = targetOf(p.findUnqualified(id));
  p.is_probing_names = outer;
  if (d && d->kind == DeclKind::Pack) {
    const auto elements = static_cast<const PackDecl *>(d)->elements;
    if (p.pack_index >= 0 && size_t(p.pack_index) < elements.size())
      d = targetOf(p.elementOfPack(const_cast<Decl *>(d)));
    else if (elements.size() == 1)
      d = targetOf(elements[0]);
  }
  return d;
}

// An operand whose value does not depend on anything.
std::vector<EncodedPart> Encoder::constant() {
  const NodeId e = p.parsePrimary();
  if (p.failed())
    return {};
  const Node &n = p.node(e);
  if (n.is(NodeKind::String))
    return {part("L"), part(n.type), part("E")};
  if (n.type->kind == TypeKind::NullPtr)
    return {part("LDnE")};
  if (!n.is(NodeKind::IntConst) && !n.is(NodeKind::FloatConst))
    return fail();
  return {part(TemplateArg::ofInteger(n.type, __int128(n.int_value)))};
}

// Whether an element of a pack stands for elements that are not known yet.
static bool isParameter(const Decl &d) {
  if (d.kind == DeclKind::Value) {
    const TemplateArg &a = static_cast<const ValueDecl &>(d).arg;
    return a.is_expansion || (a.param && a.count);
  }
  if (d.kind == DeclKind::Typedef)
    return d.type->kind == TypeKind::PackExpansion || (d.type->kind == TypeKind::TemplateParam && d.type->is_variadic);
  return d.kind == DeclKind::Pack || !d.type || d.type->is_dependent;
}

// Reads the pattern from `start` to `end` for each element of its packs: `f` gets it, and whether it stands for more.
template <class F> void Encoder::forEachElement(const Token *start, const Token *end, unsigned min_precedence, F f) {
  std::vector<const PackDecl *> known;
  p.findPacks(start, end, known);
  const size_t size = known.empty() ? 1 : p.packSize(start, end);
  for (size_t i = 0; i != size && !p.failed(); ++i) {
    const Parser::PackIndexGuard guard(p, known.empty() ? p.pack_index : int32_t(i));
    p.t = start;
    const Parts element = expression(min_precedence);
    if (!p.failed() && p.t != end)
      fail();
    f(element, known.empty() || isParameter(*targetOf(known[0]->elements[i])));
  }
  p.t = end;
}

// Elements up to `close`, which it takes. Returns whether it was one expression without an ellipsis.
bool Encoder::list(Parts &to, Tok close) {
  size_t num_elements = 0;
  bool has_expansion = false;
  while (!p.at(close) && !p.failed()) {
    ++num_elements;
    const Token *const start = p.t, *const dots = p.ellipsisAfter(start);
    if (dots)
      forEachElement(start, dots, 1, [&](const Parts &element, bool is_pack) {
        if (is_pack)
          to.push_back(part("sp"));
        add(to, element);
      });
    else
      add(to, expression(1));
    has_expansion |= dots != nullptr;
    if (dots)
      p.expect(Tok::Ellipsis);
    if (!p.accept(Tok::Comma))
      break;
  }
  p.expect(close);
  return num_elements == 1 && !has_expansion;
}

// The arguments of a template, from "<".
void Encoder::arguments(Parts &to, const Template *of) {
  std::vector<TemplateArg> args;
  if (!p.parseTemplateArgs(args, of))
    return;
  to.push_back(part("I"));
  for (const TemplateArg &a : args) {
    const bool is_value = a.kind == TemplateArg::Tokens;
    to.push_back(part(is_value ? "X" : ""));
    to.push_back(part(a));
    to.push_back(part(is_value ? "E" : ""));
  }
  to.push_back(part("E"));
}

// T(...) or T{...}
std::vector<EncodedPart> Encoder::construct(QualType t) {
  Parts elements;
  const bool is_list = p.at(Tok::LBrace);
  p.next();
  const bool is_single = list(elements, is_list ? Tok::RBrace : Tok::RParen) && !is_list;
  Parts all{part(is_list ? "tl" : "cv"), part(t)};
  if (!is_list && !is_single)
    all.push_back(part("_"));
  add(all, elements);
  if (!is_single)
    all.push_back(part("E"));
  return all;
}

// Of sizeof, alignof and typeid.
std::vector<EncodedPart> Encoder::typeOrValue(std::string_view type_code, std::string_view value_code) {
  if (!p.at(Tok::LParen) || !p.isCastAt(true)) {
    const Token *const start = p.t;
    const Parts operand = unary();
    if (p.failed() || type_code == "ti" || p.isDependent(start, p.t))
      return operation(value_code, operand);
    p.t = start - 1;
    const NodeId e = p.parseUnary();
    return p.failed() ? Parts() : Parts{part(TemplateArg::ofInteger(p.types.sizeType(), p.node(e).int_value))};
  }
  p.next();
  QualType t = p.parseTypeName();
  p.expect(Tok::RParen);
  if (p.failed())
    return {};
  if (t->is_dependent || type_code == "ti")
    return {part(type_code), part(t)};
  t = t->isReference() ? t.element() : t;
  if (!p.requireComplete(t, p.t->loc))
    return {};
  return {part(TemplateArg::ofInteger(p.types.sizeType(), type_code == "st" ? sizeOf(t) : alignOf(t)))};
}

// Behind sizeof...
std::vector<EncodedPart> Encoder::packSize() {
  p.expect(Tok::LParen);
  if (!p.at(Tok::Identifier))
    return fail();
  const Decl *d = declOf(p.t->ident);
  p.next();
  p.expect(Tok::RParen);
  if (p.failed() || !d)
    return fail();
  if (d->kind == DeclKind::Variable)
    return operation("sZ", functionParam(*static_cast<const Variable *>(d), 0));
  if (d->kind == DeclKind::Typedef) {
    const QualType pack = d->type->kind == TypeKind::PackExpansion ? d->type.element() : d->type;
    // The name of the parameter, which nothing refers to later.
    const uint32_t index = pack->count;
    if (pack->kind == TypeKind::TemplateParam)
      return {part("sZT" + (index ? std::to_string(index - 1) : "") + "_")};
  }
  if (d->kind == DeclKind::Value && static_cast<const ValueDecl *>(d)->arg.param)
    return {part("sZ"), part(static_cast<const ValueDecl *>(d)->arg)};
  return fail();
}

static std::string indexText(uint32_t index) { return (index ? std::to_string(index - 1) : "") + '_'; }

std::vector<EncodedPart> Encoder::functionParam(const Variable &v, unsigned quals) {
  std::string text = quals & QualType::Volatile ? "V" : "";
  text += quals & QualType::Const ? "K" : "";
  EncodedPart e = part(text + indexText(v.local_number));
  e.is_param = true, e.list_depth = int(v.list_depth) - int(num_lists);
  return {e};
}

// Of a requires expression. `depth`: the number of lists between it and its own.
std::vector<EncodedPart> Encoder::requiredParam(uint32_t depth, uint32_t index) {
  return {part((depth ? "fL" + std::to_string(depth - 1) + 'p' : "fp") + indexText(index))};
}

// requires (parameters) { ... }
std::vector<EncodedPart> Encoder::requirements() {
  p.next();
  const Parser::ScopeGuard scope(p);
  const size_t num_outer = required_params.size();
  const bool has_list = p.at(Tok::LParen);
  Parts all{part(has_list ? "rQ" : "rq")};
  if (has_list) {
    std::vector<Variable *> params;
    std::vector<QualType> param_types;
    std::vector<PackDecl *> packs;
    p.parseParameterList(params, param_types, packs);
    if (p.failed())
      return {};
    ++num_lists;
    for (uint32_t i = 0; i != params.size(); ++i) {
      required_params.push_back({params[i]->name, i});
      all.push_back(part(params[i]->type.unqualified()));
    }
    all.push_back(part(params.empty() ? "v_" : "_"));
  }
  p.expect(Tok::LBrace);
  while (!p.at(Tok::RBrace) && !p.failed())
    add(all, requirement());
  p.expect(Tok::RBrace);
  required_params.resize(num_outer), num_lists -= has_list;
  all.push_back(part("E"));
  return all;
}

std::vector<EncodedPart> Encoder::requirement() {
  Parts all;
  if (p.at(Tok::Typename) && !p.peek(2).is(Tok::LParen)) {
    p.next();
    const QualType type = p.parseTypeOfName(true);
    if (!type)
      return fail();
    all = {part("T"), part(type)};
  } else if (p.accept(Tok::Requires)) {
    all = operation("Q", expression(1));
  } else if (p.accept(Tok::LBrace)) {
    all = operation("X", expression(0));
    p.expect(Tok::RBrace);
    if (p.accept(Tok::Noexcept))
      all.push_back(part("N"));
    if (p.accept(Tok::Arrow))
      all.push_back(part("R")), add(all, typeConstraint());
  } else {
    all = operation("X", expression(0));
  }
  p.expect(Tok::Semi);
  return all;
}

// The name of a concept, perhaps with arguments.
std::vector<EncodedPart> Encoder::typeConstraint() {
  const Token *after;
  Template *concept_decl = p.conceptAt(p.t, after);
  QualifiedName q;
  if (!concept_decl || !p.parseScope(q))
    return fail();
  p.next();
  std::vector<TemplateArg> args;
  if (!p.at(Tok::Less)) {
    TemplateArg a;
    a.kind = TemplateArg::Template, a.decl = concept_decl;
    return {part(a)};
  }
  if (!p.parseTemplateArgs(args))
    return {};
  return {part(p.types.templateId(concept_decl, p.arena.copy(std::span<const TemplateArg>(args))))};
}

// Whether the tokens name a pack.
bool Encoder::hasPack(const Token *from, const Token *to) {
  for (const Token *q = from; q != to; ++q) {
    if (!q->is(Tok::Identifier) || q[-1].is(Tok::Dot) || q[-1].is(Tok::Arrow) || q[-1].is(Tok::ColonColon))
      continue;
    const bool outer = std::exchange(p.is_probing_names, true);
    const Decl *d = targetOf(p.findUnqualified(q->ident));
    p.is_probing_names = outer;
    if (d &&
        (d->kind == DeclKind::Pack || (d->kind == DeclKind::Value && static_cast<const ValueDecl *>(d)->arg.count) ||
         (d->kind == DeclKind::Typedef && d->type->kind == TypeKind::TemplateParam && d->type->is_variadic)))
      return true;
  }
  return false;
}

// (e), or a fold expression.
std::vector<EncodedPart> Encoder::parenthesized() {
  const Token *const open = p.t, *const close = p.afterBracket(open) - 1,
                     *const dots = p.ellipsisOfFold(open + 1, close);
  p.next();
  if (!dots) {
    Parts e = expression(0);
    p.expect(Tok::RParen);
    return e;
  }
  const bool has_left = dots != open + 1, has_right = dots + 1 != close;
  const Tok op = dots[has_left ? -1 : 1].kind;
  const bool is_right = has_left && (!has_right || hasPack(open + 1, dots - 1));
  Parts result;
  if (has_left && has_right) {
    p.t = is_right ? dots + 2 : open + 1;
    result = cast();
  }
  std::vector<std::pair<Parts, bool>> elements;
  // No operator binds as strongly as ~0: the operand is a cast expression.
  auto add_element = [&](const Parts &e, bool is_pack) { elements.push_back({e, is_pack}); };
  if (is_right)
    forEachElement(open + 1, dots - 1, ~0u, add_element);
  else
    forEachElement(dots + 2, close, ~0u, add_element);
  if (is_right)
    std::ranges::reverse(elements);
  // What is not known remains a fold expression, whose initial value is the result so far.
  for (const auto &[e, is_pack] : elements) {
    Parts all;
    if (is_pack)
      all.push_back(part(result.empty() ? (is_right ? "fr" : "fl") : is_right ? "fR" : "fL"));
    if (is_pack || !result.empty())
      all.push_back(part(operatorCode(op, false)));
    add(all, is_right ? e : result), add(all, is_right ? result : e);
    result = std::move(all);
  }
  p.t = close;
  p.expect(Tok::RParen);
  if (!result.empty() || p.failed())
    return result;
  if (op != Tok::AmpAmp && op != Tok::PipePipe && op != Tok::Comma)
    return fail();
  return {part(op == Tok::Comma ? "cvv_E" : op == Tok::AmpAmp ? "Lb1E" : "Lb0E")};
}

// __is_same(T, U)
std::vector<EncodedPart> Encoder::trait() {
  Parts all{part("u"), name(p.t->ident)};
  p.next(), p.next();
  do {
    const QualType t = p.parseTypeName();
    if (p.failed())
      return {};
    all.push_back(part(p.accept(Tok::Ellipsis) ? p.types.packExpansion(t) : t));
  } while (p.accept(Tok::Comma));
  p.expect(Tok::RParen);
  all.push_back(part("E"));
  return all;
}

std::vector<EncodedPart> Encoder::operatorName() {
  QualifiedName q;
  if (!p.parseOperatorName(q) || q.function_kind != FunctionKind::Operator)
    return fail();
  Parts all{part("on"), part(operatorCode(q.op, false, q.is_array_operator))};
  return all;
}

// An identifier with nothing before it, or nothing if it is not known what it is.
std::vector<EncodedPart> Encoder::plainName() {
  const Identifier *const id = p.t->ident;
  for (size_t i = required_params.size(); i--;)
    if (required_params[i].first == id)
      return p.next(), requiredParam(num_lists - !is_clause, required_params[i].second);
  const Decl *d = declOf(id);
  if (!d)
    return {};
  if (d->kind == DeclKind::Pack)
    return fail();
  if (d->kind == DeclKind::Value) {
    TemplateArg a = static_cast<const ValueDecl *>(d)->arg;
    a.is_expansion = false;
    return p.next(), Parts{part(a)};
  }
  if (d->kind == DeclKind::Variable && static_cast<const Variable *>(d)->is_parameter)
    return p.next(), functionParam(*static_cast<const Variable *>(d), d->type.quals());
  return {};
}

// The function that a call beginning with the name at `start` calls, or the variable of that name; null if that depends
// on parameters.
const Decl *Encoder::resolve(const Token *start) {
  const bool is_call = p.at(Tok::LParen) && p.t != end;
  if (p.isDependent(start, is_call ? p.afterBracket(p.t) : p.t))
    return nullptr;
  Parser::Trial trial(p);
  p.t = start;
  NodeId e = p.parsePrimary();
  if (is_call && !p.failed())
    p.expect(Tok::LParen), e = p.parseCall(e, start->loc);
  if (p.failed())
    return nullptr;
  Node n = p.node(e);
  while (n.is(NodeKind::Deref) || n.is(NodeKind::Load) || n.is(NodeKind::Decay) || n.is(NodeKind::Call))
    n = p.node(n.a);
  return n.is(NodeKind::DeclRef) || n.is(NodeKind::VirtualCallee) ? n.decl : nullptr;
}

// A name with what is before it.
std::vector<EncodedPart> Encoder::named() {
  if (p.at(Tok::Identifier) && !p.peek().is(Tok::ColonColon)) {
    if (p.peek().is(Tok::LParen) && p.isTypeTrait(p.t->ident->name))
      return trait();
    if (Parts known = plainName(); !known.empty() || p.failed())
      return known;
  }
  const Token *const start = p.t;
  QualifiedName q;
  if (!p.parseScope(q))
    return fail();
  // It also reads a name with arguments.
  const Token *last = q.is_parsed ? &p.tokens[q.args_token] - 1 : p.t;
  last -= q.is_parsed && last[-1].is(Tok::Template);
  const bool is_dependent = q.scope_type && !q.scope;
  p.t = start, p.is_half_read = false;
  Parts all, type, qualifiers;
  const bool is_global = p.accept(Tok::ColonColon);
  if (p.at(Tok::Decltype)) {
    type.push_back(part(p.parseDecltype()));
    p.expect(Tok::ColonColon);
  } else if (p.at(Tok::Identifier) && p.t != last && !is_global && p.peek().is(Tok::ColonColon)) {
    // The first one can be a parameter.
    const Decl *d = declOf(p.t->ident);
    if (d && d->kind == DeclKind::Typedef && d->type->kind == TypeKind::TemplateParam)
      type.push_back(part(d->type)), p.next(), p.next();
  }
  while (p.t != last && !p.failed()) {
    p.accept(Tok::Template);
    if (!p.at(Tok::Identifier))
      return fail();
    qualifiers.push_back(name(p.t->ident));
    p.next();
    if (p.at(Tok::Less))
      arguments(qualifiers, nullptr);
    p.expect(Tok::ColonColon);
  }
  if (p.failed())
    return {};
  const bool says_template = p.accept(Tok::Template);
  Parts own;
  const Token *const id = p.t;
  Decl *d = nullptr;
  bool is_overloaded = false;
  if (p.at(Tok::Operator)) {
    own = operatorName();
  } else if (p.at(Tok::Identifier)) {
    own.push_back(name(id->ident));
    q.name = id->ident;
    if (!is_dependent) {
      d = q.is_qualified ? p.lookupName(q) : p.findUnqualified(id->ident);
      is_overloaded = d && d->next;
      d = targetOf(d);
    }
    p.next();
  } else {
    return fail();
  }
  Decl *tmpl = d;
  while (tmpl && tmpl->kind != DeclKind::Template)
    tmpl = targetOf(tmpl->next);
  const bool has_args = p.at(Tok::Less) && p.t != end && (says_template || tmpl || q.is_parsed);
  if (has_args)
    arguments(own, nullptr);
  if (p.failed())
    return {};
  const bool is_call = p.at(Tok::LParen) && p.t != end;
  if (is_dependent)
    d = nullptr;
  else if (has_args || (!d && is_call && !q.is_qualified) || (d && (is_overloaded || d->next)) ||
           (is_call && d && d->kind != DeclKind::Function) ||
           (is_call && d && !q.is_qualified && !static_cast<Function *>(d)->parent))
    d = const_cast<Decl *>(resolve(start));
  if (d) {
    // Something that depends on nothing: the declaration itself.
    if (d->kind == DeclKind::Value)
      return {part(static_cast<const ValueDecl *>(d)->arg)};
    if (d->kind == DeclKind::EnumConstant)
      return {part(TemplateArg::ofInteger(d->type, static_cast<const EnumConstant *>(d)->value))};
    const auto *f = d->kind == DeclKind::Function ? static_cast<const Function *>(d) : nullptr;
    if (p.this_type && (d->kind == DeclKind::Field || (f && f->parent && !f->is_static_member))) {
      Parts member{part("dtdefpT")};
      add(member, own);
      return member;
    }
    if (d->kind == DeclKind::Variable || d->kind == DeclKind::Field || f) {
      TemplateArg a;
      a.kind = TemplateArg::Address, a.type = p.types.referenceTo(d->type, false), a.decl = d;
      return {part(a)};
    }
  }
  if (is_call && !is_dependent && id->is(Tok::Identifier) && id->ident->name.starts_with("__builtin_"))
    return {part("L_Z"), own[0], part("E")};
  if (is_global)
    all.push_back(part("gs"));
  if (!qualifiers.empty() || !type.empty())
    all.push_back(part(!type.empty() && !qualifiers.empty() ? "srN" : "sr"));
  add(all, type), add(all, qualifiers);
  if (!qualifiers.empty())
    all.push_back(part("E"));
  add(all, own);
  return all;
}

std::vector<EncodedPart> Encoder::primary() {
  const Tok kind = p.t->kind;
  switch (kind) {
  case Tok::Number:
  case Tok::Char:
  case Tok::String:
  case Tok::True:
  case Tok::False:
  case Tok::Nullptr:
    return constant();
  case Tok::Requires:
    return requirements();
  case Tok::This:
    p.next();
    return {part("fpT")};
  case Tok::LParen:
    return parenthesized();
  case Tok::StaticCast:
  case Tok::DynamicCast:
  case Tok::ConstCast:
  case Tok::ReinterpretCast: {
    p.next();
    p.expect(Tok::Less);
    p.is_greater_end = true;
    const QualType t = p.parseTypeName();
    p.is_greater_end = false;
    if (!p.failed())
      p.expectGreater();
    p.expect(Tok::LParen);
    if (p.failed())
      return {};
    Parts all{part(kind == Tok::StaticCast    ? "sc"
                   : kind == Tok::DynamicCast ? "dc"
                   : kind == Tok::ConstCast   ? "cc"
                                              : "rc"),
              part(t)};
    add(all, expression(0));
    p.expect(Tok::RParen);
    return all;
  }
  case Tok::Typeid:
    p.next();
    return typeOrValue("ti", "te");
  case Tok::Operator:
    return named();
  case Tok::Identifier:
  case Tok::ColonColon:
  case Tok::Decltype:
  case Tok::Typename: {
    const Token *const start = p.t;
    const bool has_typename = p.accept(Tok::Typename);
    const QualType type = p.parseTypeOfName(has_typename);
    if (p.failed())
      return {};
    // Without typename a member that is not known is a function.
    if (type && (p.at(Tok::LParen) || p.at(Tok::LBrace)) &&
        (type->kind != TypeKind::DependentName || has_typename || p.t[-1].is(Tok::RParen)))
      return construct(type);
    p.t = start;
    return has_typename ? fail() : named();
  }
  default:
    break;
  }
  if (!p.isTypeStart(*p.t))
    return fail();
  DeclSpec spec;
  p.parseSpecifiers(spec, /*is_type_only=*/true);
  return !p.failed() && (p.at(Tok::LParen) || p.at(Tok::LBrace)) ? construct(spec.type) : fail();
}

std::vector<EncodedPart> Encoder::postfix() {
  Parts e = primary();
  while (!p.failed() && p.t != end) {
    if (p.accept(Tok::LParen)) {
      e = operation("cl", e);
      list(e, Tok::RParen);
      e.push_back(part("E"));
    } else if (p.accept(Tok::LBracket)) {
      e = operation("ix", e, expression(0));
      p.expect(Tok::RBracket);
    } else if (p.at(Tok::Dot) || p.at(Tok::Arrow)) {
      e = operation(p.at(Tok::Dot) ? "dt" : "pt", e);
      p.next();
      const bool says_template = p.accept(Tok::Template);
      if (p.at(Tok::Operator)) {
        add(e, operatorName());
      } else if (p.at(Tok::Identifier) && !p.peek().is(Tok::ColonColon)) {
        e.push_back(name(p.t->ident));
        p.next();
      } else {
        return fail();
      }
      if (says_template && p.at(Tok::Less))
        arguments(e, nullptr);
    } else if (p.at(Tok::PlusPlus) || p.at(Tok::MinusMinus)) {
      e = operation(p.at(Tok::PlusPlus) ? "pp" : "mm", e);
      p.next();
    } else {
      break;
    }
  }
  return e;
}

// new T(...)
std::vector<EncodedPart> Encoder::allocation() {
  Parts all{part(p.accept(Tok::ColonColon) ? "gsnw" : "nw")};
  p.next();
  if (p.at(Tok::LParen) && !p.isCastAt())
    p.next(), list(all, Tok::RParen);
  all.push_back(part("_"));
  DeclSpec spec;
  if (!p.failed())
    p.parseSpecifiers(spec, /*is_type_only=*/true);
  if (p.failed() || p.at(Tok::Star) || p.at(Tok::LBracket))
    return fail();
  all.push_back(part(spec.type));
  if (p.at(Tok::LParen) || p.at(Tok::LBrace)) {
    const bool is_list = p.at(Tok::LBrace);
    p.next();
    all.push_back(part(is_list ? "il" : "pi"));
    list(all, is_list ? Tok::RBrace : Tok::RParen);
  }
  all.push_back(part("E"));
  return all;
}

std::vector<EncodedPart> Encoder::unary() {
  const Tok kind = p.t->kind;
  switch (kind) {
  case Tok::Plus:
  case Tok::Minus:
  case Tok::Star:
  case Tok::Amp:
  case Tok::Tilde:
  case Tok::Exclaim:
  // clang does not tell ++x from x++.
  case Tok::PlusPlus:
  case Tok::MinusMinus:
    p.next();
    return operation(operatorCode(kind, true), cast());
  case Tok::Sizeof:
    p.next();
    return p.accept(Tok::Ellipsis) ? packSize() : typeOrValue("st", "sz");
  case Tok::Alignof:
    p.next();
    return typeOrValue("at", "az");
  case Tok::Noexcept: {
    p.next();
    p.expect(Tok::LParen);
    Parts e = expression(0);
    p.expect(Tok::RParen);
    return operation("nx", e);
  }
  case Tok::New:
    return allocation();
  case Tok::ColonColon:
    if (p.peek().is(Tok::New))
      return allocation();
    [[fallthrough]];
  default:
    return postfix();
  }
}

std::vector<EncodedPart> Encoder::cast() {
  if (p.failed())
    return {};
  if (!p.at(Tok::LParen) || !p.isCastAt())
    return unary();
  p.next();
  const QualType t = p.parseTypeName();
  p.expect(Tok::RParen);
  if (p.failed() || p.at(Tok::LBrace))
    return fail();
  Parts all{part("cv"), part(t)};
  add(all, cast());
  return all;
}

// `min_precedence`: 0 also takes commas.
std::vector<EncodedPart> Encoder::expression(unsigned min_precedence) {
  Parts l = cast();
  while (!p.failed() && p.t != end) {
    const Tok op = p.t->kind;
    const bool is_assignment = op == Tok::Equal || p.assignmentOperator(op) != NodeKind::Null;
    // ?: and assignments are weaker than the others, which begin at 1.
    const unsigned precedence = is_assignment || op == Tok::Question ? 1
                                : op == Tok::Comma                   ? 0
                                                                     : p.operatorInfo(op).precedence + 1;
    if (precedence < min_precedence || (precedence == 1 && !is_assignment && op != Tok::Question) ||
        p.peek().is(Tok::Ellipsis))
      break;
    p.next();
    if (op == Tok::Question) {
      const Parts then = expression(0);
      p.expect(Tok::Colon);
      l = operation("qu", l, then), add(l, expression(1));
      continue;
    }
    // Assignments are from the right to the left.
    const Parts r = expression(is_assignment ? 1 : precedence + 1);
    l = operation(op == Tok::DotStar ? "ds" : operatorCode(op, false), l, r);
  }
  return l;
}

// The name of a concept in front of a parameter.
std::span<const EncodedPart> Parser::encodeConstraint(const Token *from, const Token *to) {
  Trial trial(*this);
  t = from;
  const std::vector<EncodedPart> parts = Encoder(*this, to, false).typeConstraint();
  return trial.succeed() ? arena.copy(std::span<const EncodedPart>(parts)) : std::span<const EncodedPart>();
}

// Parses `from` to `to`. The result is empty if there is no encoding.
std::span<const EncodedPart> Parser::encode(const Token *from, const Token *to, bool is_clause) {
  Trial trial(*this);
  const UnevaluatedGuard guard(*this);
  const Token *const outer = std::exchange(t, from);
  const bool half = std::exchange(is_half_read, false), outer_end = std::exchange(is_greater_end, false);
  std::vector<EncodedPart> parts = Encoder(*this, to, is_clause).expression(0);
  const bool is_whole = !failed() && t == to;
  t = outer, is_half_read = half, is_greater_end = outer_end;
  return trial.succeed() && is_whole ? arena.copy(std::span<const EncodedPart>(parts)) : std::span<const EncodedPart>();
}

// The text of an expression or of decltype(...), with its encoding.
Identifier *Parser::encodedText(const Token *p, const Token *end) {
  Identifier *id = canonicalText(p, end);
  if (id->tag || failed())
    return id;
  auto *e = arena.create<EncodedText>();
  id->tag = e;
  if (isTypeTransform(p)) {
    Trial trial(*this);
    const Token *const outer = std::exchange(t, p + 2);
    const bool half = std::exchange(is_half_read, false);
    const QualType type = parseTypeName();
    const bool is_whole = !failed() && t == end - 1;
    t = outer, is_half_read = half;
    if (trial.succeed() && is_whole) {
      const std::string_view name = p->ident->name;
      const EncodedPart parts[] = {{arena.save("u" + std::to_string(name.size()) + std::string(name) + "I"), {}},
                                   {{}, TemplateArg::ofType(type)},
                                   {"E", {}}};
      e->parts = arena.copy(std::span<const EncodedPart>(parts));
    }
  } else {
    const bool is_type = (p->is(Tok::Decltype) || p->is(Tok::Typeof)) && afterBracket(p + 1) == end;
    e->parts = is_type ? encode(p + 2, end - 1) : encode(p, end);
  }
  return id;
}

// Declares what the members behind `open` declare, up to the token `end`: types, templates, static members. They only
// stand for the names in the pattern of the class. Returns the scope for what is at `end`.
DeclScope *Parser::declareMembers(const Token *open, uint32_t end, DeclScope *scope, Record &owner) {
  auto add = [&](Decl *d) {
    d->scope = &owner.members;
    Decl *&slot = scope->slot(d->name, arena);
    scope->count += !slot;
    d->next = isFunctionLike(d) ? slot : nullptr;
    slot = d;
  };
  names = scope, t = open + 1;
  while (indexOf(t) < end && !at(Tok::RBrace) && !at(Tok::Eof) && !failed()) {
    const OutlineEntry e = Outliner(tokens, identifiers).read(t, owner.name);
    if (e.shape == OutlineEntry::Unknown || !e.end) {
      skipMember();
      continue;
    }
    const bool is_class = e.shape == OutlineEntry::Class, is_alias = e.shape == OutlineEntry::Alias;
    if (!e.name || e.is_friend) {
    } else if (e.is_template) {
      Trial trial(*this);
      if (is_class || is_alias || (e.shape == OutlineEntry::Variable && e.is_static))
        parseTemplate(nullptr);
      if (Decl *d = trial.succeed() ? scope->findKnown(e.name) : nullptr; d && d->kind == DeclKind::Template)
        d->scope = &owner.members;
    } else if (is_class) {
      Record *r = createRecord(e.name, false, t->loc, &owner.members);
      add(r);
      const Token *body = t;
      while (indexOf(body) < e.end && !body->is(Tok::LBrace))
        body = body->is(Tok::LParen) ? afterBracket(body) : body + 1;
      if (indexOf(body) < end && end < e.end)
        return declareMembers(body, end, createScope(scope), *r);
    } else if (e.shape == OutlineEntry::Enum) {
      auto *enumeration = create<Enum>(DeclKind::Enum, t->loc, e.name, {});
      enumeration->type = types.enumeration(enumeration);
      add(enumeration);
    } else if (is_alias || e.shape == OutlineEntry::Typedef) {
      declareForGuides(*scope);
    } else if (e.is_static) {
      Trial trial(*this);
      DeclSpec spec;
      Declarator d;
      parseSpecifiers(spec);
      if (!failed())
        parseDeclarator(spec.type, d);
      if (trial.succeed() && d.name) {
        Entity *member;
        if (d.type->isFunction()) {
          auto *f = create<Function>(DeclKind::Function, e.token, d.name, d.type);
          f->is_static_member = true, f->parent = &owner, member = f;
        } else {
          member = create<Variable>(DeclKind::Variable, e.token, d.name, d.type);
        }
        member->linkage = Linkage::External;
        add(member);
      }
    }
    t = &tokens[e.end];
  }
  return scope;
}

// The declaration of `f`, or of the template `tmpl` for it, is read again, as far as it says what template arguments
// have to satisfy.
void Parser::encodeConstraints(Function &f, const Template *tmpl) {
  auto *c = arena.create<EncodedConstraints>();
  f.constraints = c;
  std::vector<const Record *> classes;
  for (const DeclScope *s = f.scope; s; s = s->parent)
    if (const auto *r = s->kind == DeclScope::Class ? static_cast<const Record *>(s->owner) : nullptr;
        r && r->instance && r->instance->from)
      classes.push_back(r);
  auto pattern_of = [](const Record &r) { return r.instance->pattern ? r.instance->pattern : r.instance->from; };
  DeclScope *scope = !classes.empty() ? pattern_of(*classes.back())->outer
                     : tmpl           ? tmpl->outer
                     : f.body_scope   ? f.body_scope
                                      : f.scope;
  unsigned level = 0;
  std::span<const TemplateArg> args;
  auto bind_params = [&](TemplateParams params, unsigned at) {
    std::vector<TemplateArg> own;
    for (const TemplateParam &p : params)
      own.push_back(dependentArg(p, at, own.size()));
    args = arena.copy(std::span<const TemplateArg>(own));
    scope = bindArguments(scope, params, args);
  };
  ContextGuard guard(*this, t, scope);
  is_signature = true;
  const uint32_t end = tmpl ? tmpl->first_token : f.declarator_token;
  auto body_at = [&](uint32_t token) {
    const Token *open = &tokens[token];
    while (!open->is(Tok::LBrace) && !open->is(Tok::Eof))
      open = open->is(Tok::LParen) ? afterBracket(open) : open + 1;
    return open;
  };
  DeclScope *around = classes.empty() ? nullptr : pattern_of(*classes.back())->scope;
  for (size_t i = classes.size(); i-- && !failed(); ++level) {
    const Template &c = *pattern_of(*classes[i]);
    bind_params(c.params, level);
    Template &primary = c.primary ? *c.primary : const_cast<Template &>(c);
    declareInjected(primary, types.templateId(&primary, c.primary ? c.pattern : args), *scope);
    // Bases that are the same in all instances.
    std::vector<DeclScope::Nominated> bases;
    auto add_bases = [&](auto &self, const Record &r) -> void {
      for (const BaseClass &b : r.bases)
        if (!b.is_dependent)
          bases.push_back({&b.record->members}), self(self, *b.record);
    };
    add_bases(add_bases, *classes[i]);
    scope->nominated = arena.copy(std::span<const DeclScope::Nominated>(bases));
    Record *r = createRecord(c.name, false, c.loc, around);
    r->scope = around;
    scope = declareMembers(body_at(c.body_token), end, scope, *r);
    // A class in it that is defined outside.
    for (const MemberDefinition *d = c.definitions; d; d = d->next) {
      if (!d->is_class || d->path.size() != 1 || d->lists.size() != 1 || d->body_token > end)
        continue;
      const Token *open = body_at(d->body_token);
      Decl *member = scope->findKnown(d->path[0]);
      if (!member || member->kind != DeclKind::Record || !open->is(Tok::LBrace) || indexOf(afterBracket(open)) < end)
        continue;
      r = static_cast<Record *>(member);
      bind_params(d->lists[0], level);
      scope = declareMembers(open, end, scope, *r);
      break;
    }
    around = &r->members;
  }
  if (tmpl)
    bind_params(tmpl->params, level);
  names = scope;
  auto encode_clause = [&](uint32_t token, bool is_leading) {
    const Token *const start = t = &tokens[token];
    skipConstraint();
    return EncodedText{encode(start, t, is_leading)};
  };
  std::vector<EncodedText> params(tmpl ? tmpl->params.size() : 0);
  for (size_t i = 0; i != params.size(); ++i)
    if (const Token *after; tmpl->params[i].has_constraint) {
      const Token *const start = &tokens[tmpl->params[i].declaration];
      if (conceptAt(start, after))
        params[i].parts = encodeConstraint(start, after);
    }
  c->params = arena.copy(std::span<const EncodedText>(params));
  if (tmpl && tmpl->requires_token)
    c->clause = encode_clause(tmpl->requires_token, true);
  if (!f.requires_token)
    return;
  ScopeGuard scope_guard(*this);
  for (Variable *p : f.params)
    if (p->name)
      bind(p);
  c->trailing_clause = encode_clause(f.requires_token, false);
}

void Parser::encodeConstraintsIn(const Decl &d) {
  for (const Decl *e = &d; e; e = functionAround(*e)) {
    if (e->kind != DeclKind::Function)
      continue;
    auto *f = const_cast<Function *>(static_cast<const Function *>(e));
    const Template *tmpl = f->instance ? f->instance->from : nullptr;
    // The name of a specialized member does not have the constraint that chose it.
    if (!tmpl && f->instance && f->instance->is_explicit_specialization)
      continue;
    if (tmpl && !tmpl->is_lambda)
      f = tmpl->function;
    if (f && !f->constraints &&
        (f->requires_token || (tmpl && !tmpl->is_lambda && (tmpl->requires_token || tmpl->has_constraint))))
      encodeConstraints(*f, tmpl);
  }
}
