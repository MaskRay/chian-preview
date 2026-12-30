//===- Parser.cpp - Tokens, scopes, pragmas -------------------------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

Parser::Parser(const ParserOptions &options, Diagnostics &diags, Arena &arena, IdentifierTable &identifiers,
               const OwnedVec<Token> &tokens, Client &client, TranslationUnit &unit)
    : options(options), diags(diags), arena(arena), identifiers(identifiers), client(client), tokens(tokens),
      types(arena, options.target), unit(unit), is_cxx(options.lang.isCXX()),
      checks_overflow(options.lang.isCXX() && !options.wrapv) {
  types.has_noexcept_types = options.lang.standard >= LangOptions::CXX17;
  t = tokens.begin();
  function_body = std::make_unique<Body>();
  body = function_body.get();
  names = &global_names;
  interpreter.wraps = options.wrapv;
  interpreter.reads_const = options.lang.isCXX();
  interpreter.has_foreign = options.lang.standard >= LangOptions::CXX23;
  client.prepare_name = [this](const Entity &e) { encodeConstraintsIn(e); };
  client.define_class = [this](const Record &r) {
    const uint32_t outer = std::exchange(read_limit, ~0u);
    completeRecord(const_cast<Record &>(r));
    read_limit = outer;
  };
  client.find_definition = [this](const Function &f) {
    if (!f.is_defined && !f.body_token)
      readDefinitionsOf(f.scope, f.name);
    if (!f.is_defined && !f.body_token)
      instantiateDefinition(const_cast<Function &>(f));
  };
}

// For debugging: the address sanitizer shows what found the error.
static void trapOnError() {
#ifndef NDEBUG
  if (getenv("LAMVIL_TRAP"))
    __builtin_trap();
#endif
}

// For debugging: why a template does not fit. A value of the variable is an error to stop at.
void Parser::traceTrial([[maybe_unused]] SourceLoc loc, [[maybe_unused]] const std::string &message) {
#ifndef NDEBUG
  const char *shown = getenv("LAMVIL_TRIALS");
  if (!shown || diags.has_failed)
    return;
  if (*shown && message.find(shown) != message.npos)
    __builtin_trap();
  const PresumedLoc p = diags.sources.presumed(loc);
  fprintf(stderr, "trial: %.*s:%u:%u: %s\n", int(p.file.size()), p.file.data(), p.line, p.column, message.c_str());
#endif
}

void Parser::fail(SourceLoc loc, std::string message) {
  if (!trial_depth)
    trapOnError();
  if (trial_depth) {
    traceTrial(loc, message);
    diags.has_failed = true;
  } else {
    is_fatal = true;
    diags.error(loc, std::move(message));
  }
  // Everything ends at the end of the file.
  t = tokens.end() - 1;
}

void Parser::unsupported(SourceLoc loc, std::string feature) {
  trapOnError();
  is_fatal = true;
  diags.unsupported(loc, std::move(feature));
  t = tokens.end() - 1;
}

// Where the declaration or statement that begins at `p` probably ends.
const Token *Parser::afterError(const Token *p) {
  const Token *const start = p;
  const bool has_body =
      !p->is(Tok::Struct) && !p->is(Tok::Class) && !p->is(Tok::Union) && !p->is(Tok::Enum) && !p->is(Tok::Typedef);
  bool is_lambda = false;
  while (!p->is(Tok::Eof) && !p->is(Tok::RBrace)) {
    is_lambda |= p->is(Tok::LBracket) && isLambdaAt(p);
    if (p->is(Tok::Semi) && !p[1].is(Tok::Else))
      return p + 1;
    if (p->is(Tok::LBrace)) {
      const bool is_body = has_body && !std::exchange(is_lambda, false) &&
                           (p == start || (!p[-1].is(Tok::Equal) && !p[-1].is(Tok::Comma) && !p[-1].is(Tok::Return) &&
                                           !p[-1].is(Tok::Greater)));
      p = afterBracket(p);
      if (is_body && !p->is(Tok::Else) && !p->is(Tok::Catch) && !(start->is(Tok::Do) && p->is(Tok::While)) &&
          !p->is(Tok::Semi) && !p->is(Tok::RParen) && !p->is(Tok::Comma))
        return p;
      continue;
    }
    p = p->is(Tok::LParen) || p->is(Tok::LBracket) ? afterBracket(p) : p + 1;
  }
  return p == start && p->is(Tok::RBrace) ? p + 1 : p;
}

bool Parser::Recovery::recover(bool stays) {
  if (p.trial_depth || !p.is_fatal || !p.diags.goOn())
    return false;
  p.is_fatal = false;
  p.names = names, p.names_depth = names_depth, p.access = access;
  p.body = body, p.function = function, p.scope = scope, p.try_scope = try_scope, p.num_loops = num_loops;
  p.switches.resize(num_switches, p.switches.empty() ? ParseContext::SwitchInfo{} : p.switches[0]);
  p.is_unevaluated = is_unevaluated, p.is_signature = is_signature, p.is_in_order = is_in_order;
  p.is_extern_c = is_extern_c;
  p.is_specialization = p.is_single_linkage = p.is_probing_names = p.is_namespace_wanted = p.is_scope_wanted = false;
  p.is_half_read = p.is_greater_end = p.is_template_arg = p.is_in_prototype = p.is_address_operand =
      p.is_nested_conversion = false;
  p.num_temporaries = 0, p.pending_sizes.clear(), p.known_name = {};
  p.t = stays ? start : p.afterError(start);
  return true;
}

const Token &Parser::peek(unsigned n) const {
  const Token *last = tokens.end() - 1;
  return t + n < last ? t[n] : *last;
}

void Parser::expect(Tok k) {
  if (at(k))
    return next();
  // The place of a semicolon is behind what is before.
  const bool is_behind = k == Tok::Semi && t != tokens.begin() && t[-1].length != Token::long_text;
  fail(is_behind ? t[-1].loc + t[-1].length : t->loc, std::string("expected '") + spelling(k) + "'");
}

void Parser::leaveScope() {
  while (!local_friends.empty() && local_friends.back().second >= depth())
    local_friends.pop_back();
  for (; !block_bounds.empty() && block_bounds.back().depth >= depth(); block_bounds.pop_back()) {
    auto [v, outside, _] = block_bounds.back();
    if (!v->type->is_unbounded)
      outside_bounds[v] = v->type;
    v->type = outside;
  }
  for (uint32_t first = scope_starts.pop(); bindings.size() != first;) {
    Binding b = bindings.pop();
    void *&slot = b.is_tag ? b.name->tag : b.name->decl;
    if (auto *d = static_cast<Decl *>(slot); d && (d == b.previous || b.previous_depth))
      d->depth = b.previous_depth;
    slot = b.previous;
  }
}

void Parser::noteBlockBound(Variable &v, QualType before) {
  if (isBlockScope() && v.type->isArray() && v.type != before)
    block_bounds.push_back({&v, before ? before : types.unboundedArrayOf(v.type.element()), depth()});
}

void Parser::bind(Decl *d, bool is_tag) {
  void *&slot = is_tag ? d->name->tag : d->name->decl;
  auto *previous = static_cast<Decl *>(slot);
  if (previous == d && d->depth == depth())
    return;
  if (depth())
    bindings.push({d->name, previous, d->depth, is_tag});
  d->depth = depth();
  slot = d;
}

Decl *Parser::lookupInScope(const Identifier *id, bool is_tag) const {
  auto *d = static_cast<Decl *>(is_tag ? id->tag : id->decl);
  if (!d || d->depth == depth())
    return d;
  // The condition or handler around the block has it.
  return !is_tag && d->depth && d->depth + 1 == depth() && depth() == controlled_depth ? d : nullptr;
}

Decl *Parser::lookupInFile(const Identifier *id) const {
  auto *d = static_cast<Decl *>(id->decl);
  for (uint32_t i = bindings.size(); i-- && d && d->depth;)
    if (bindings[i].name == id && !bindings[i].is_tag)
      d = bindings[i].previous;
  return d;
}

bool Parser::isTypeStart(const Token &token) {
  switch (token.kind) {
  case Tok::Void:
  case Tok::Bool:
  case Tok::BoolCXX:
  case Tok::CharType:
  case Tok::Short:
  case Tok::Int:
  case Tok::Long:
  case Tok::Float:
  case Tok::Double:
  case Tok::Signed:
  case Tok::Unsigned:
  case Tok::Struct:
  case Tok::Union:
  case Tok::Enum:
  case Tok::Complex:
  case Tok::Imaginary:
  case Tok::Atomic:
  case Tok::BitInt:
  case Tok::Float16:
  case Tok::BFloat16:
  case Tok::Float128:
  case Tok::Int128:
  case Tok::Typeof:
  case Tok::TypeofUnqual:
  case Tok::AutoType:
    return true;
  case Tok::Class:
  case Tok::WChar:
  case Tok::Char8:
  case Tok::Char16:
  case Tok::Char32:
  case Tok::Typename:
    return true;
  case Tok::Decltype:
    return !afterBracket(&token + 1)->is(Tok::ColonColon) || isTypeNameAt(&token);
  case Tok::Auto:
    return is_cxx && options.lang.standard >= LangOptions::CXX11;
  case Tok::ColonColon:
    return isTypeNameAt(&token);
  case Tok::Identifier: {
    if (is_cxx)
      return isTypeNameAt(&token);
    const Decl *d = lookup(token.ident);
    return d && d->kind == DeclKind::Typedef;
  }
  default:
    return false;
  }
}

bool Parser::isTypeName(const Token &token) {
  switch (token.kind) {
  case Tok::Const:
  case Tok::Volatile:
  case Tok::Restrict:
  case Tok::Nullability:
    return true;
  case Tok::Extension:
    return &token + 1 < tokens.end() && isTypeName((&token)[1]);
  case Tok::Attribute:
    return true;
  default:
    return isTypeStart(token);
  }
}

bool Parser::isDeclarationStart(const Token &token) {
  if (is_cxx)
    return isDeclarationCXX(&token);
  switch (token.kind) {
  case Tok::Typedef:
  case Tok::Extern:
  case Tok::Static:
  case Tok::Auto:
  case Tok::Register:
  case Tok::Thread:
  case Tok::ThreadLocal:
  case Tok::Inline:
  case Tok::Noreturn:
  case Tok::Alignas:
  case Tok::StaticAssert:
  case Tok::Constexpr:
    return true;
  case Tok::LBracket:
  case Tok::Attribute: {
    // Attributes of a statement, or of a declaration.
    const bool is_gnu = token.is(Tok::Attribute);
    if (!is_gnu && !(&token)[1].is(Tok::LBracket))
      return false;
    const Token *after = &token;
    while (after->is(Tok::Attribute) || (after->is(Tok::LBracket) && after[1].is(Tok::LBracket)))
      after = afterBracket(after->is(Tok::Attribute) ? after + 1 : after);
    return isDeclarationStart(*after);
  }
  default:
    return isTypeName(token);
  }
}

void Parser::parsePragma() {
  const SourceLoc loc = t->loc;
  next();
  auto word = [&]() -> std::string_view { return at(Tok::Identifier) ? t->ident->name : ""; };
  auto skip_line = [&] {
    while (!at(Tok::PragmaEnd) && !at(Tok::Eof))
      next();
    accept(Tok::PragmaEnd);
  };
  std::string_view kind = word();
  next();
  if (kind == "pack") {
    // pack(), pack(n), pack(push, name, n), pack(pop, name, n). Others are ignored, as clang does it.
    std::string_view action, name;
    std::optional<uint32_t> value;
    if (!accept(Tok::LParen))
      return skip_line();
    if (word() == "push" || word() == "pop" || word() == "show") {
      action = word();
      next();
      if (at(Tok::Comma) && peek().is(Tok::Identifier)) {
        next();
        name = word();
        next();
      }
      if (at(Tok::Comma) && peek().is(Tok::Number))
        next();
      else if (!at(Tok::RParen))
        return skip_line();
    }
    if (at(Tok::Number)) {
      value = strtoul(textOf(*t).data(), nullptr, 0);
      next();
    }
    if (!at(Tok::RParen))
      return skip_line();
    if (value && (*value > 16 || (*value && !std::has_single_bit(*value))))
      return fail(loc, "invalid value of #pragma pack");
    if (action == "push") {
      pack_stack.push_back({name, pack});
    } else if (action == "pop") {
      const auto found = std::find_if(pack_stack.rbegin(), pack_stack.rend(),
                                      [&](const auto &e) { return name.empty() || e.first == name; });
      if (found == pack_stack.rend())
        return skip_line();
      pack = found->second;
      pack_stack.erase(found.base() - 1, pack_stack.end());
    }
    if (value || action.empty())
      pack = value.value_or(0);
  } else if (kind == "weak") {
    if (at(Tok::Identifier))
      weak_names.push_back(t->ident);
    next();
    if (at(Tok::Equal))
      return unsupported(loc, "#pragma weak with an alias");
  } else if (kind == "GCC") {
    next();
    if (word() == "push") {
      next();
      if (!accept(Tok::LParen) || (!at(Tok::Identifier) && !at(Tok::Default)) || !peek().is(Tok::RParen))
        return skip_line();
      visibility_stack.push_back(visibility);
      visibility = word() == "hidden" || word() == "internal" ? 3 : word() == "protected" ? 4 : 1;
      if (at(Tok::Default))
        visibility = 1;
    } else if (word() == "pop" && !visibility_stack.empty()) {
      visibility = visibility_stack.back();
      visibility_stack.pop_back();
    }
  } else if (kind == "STDC") {
    std::string_view name = word();
    next();
    if (name == "FP_CONTRACT" && word() == "OFF")
      client.disableContraction();
    if (word() == "ON" && name != "FP_CONTRACT")
      return unsupported(loc, "#pragma STDC " + std::string(name));
  } else {
    return unsupported(loc, "#pragma " + std::string(kind));
  }
  skip_line();
}

void Parser::addPredefined() {
  auto type_name = [&](std::string_view name, QualType type) {
    Decl *d = create<Decl>(DeclKind::Typedef, 0, &identifiers.get(name), type);
    is_cxx ? declare(d, global_names) : bind(d);
    d->order = 0;
  };
  type_name("__int128_t", types.get(TypeKind::Int128));
  type_name("__uint128_t", types.get(TypeKind::UInt128));
  if (options.target.isMacOS()) {
    va_list_type = types.pointerTo(types.charType());
    return type_name("__builtin_va_list", va_list_type);
  }
  // What va_start fills, as the psABI says.
  Record *r = create<Record>(DeclKind::Record, 0, &identifiers.get("__va_list_tag"), {});
  r->type = types.record(r);
  r->members.kind = DeclScope::Class, r->members.owner = r, r->members.parent = &global_names;
  std::vector<Field *> fields;
  QualType unsigned_type = types.get(TypeKind::UInt), pointer = types.pointerTo(types.voidType());
  for (auto [name, type] : {std::pair("gp_offset", unsigned_type), std::pair("fp_offset", unsigned_type),
                            std::pair("overflow_arg_area", pointer), std::pair("reg_save_area", pointer)}) {
    fields.push_back(create<Field>(DeclKind::Field, 0, &identifiers.get(name), type));
    fields.back()->index = fields.size() - 1;
  }
  if (is_cxx) {
    completeOwnRecord(*r, fields, 0);
  } else {
    r->fields = arena.copy(std::span<Field *const>(fields));
    layOut(*r, 0, false, 0, false, options.target);
    r->is_complete = true;
  }
  va_list_type = types.arrayOf(r->type, 1);
  type_name("__builtin_va_list", va_list_type);
}

void Parser::run() {
  addBuiltins(identifiers);
  addPredefined();
  if (is_cxx) {
    declareOperatorsNew();
    addBuiltinTemplates();
  }
  while (!at(Tok::Eof)) {
    const Token *const start = t;
    Recovery recovery(*this);
    if (is_cxx)
      parseTopLevel();
    else if (at(Tok::PragmaBegin))
      parsePragma();
    else
      parseExternalDeclaration();
    if (t == start)
      fail(t->loc, "expected a declaration");
    if (failed() && !recovery.recover())
      return;
  }
  for (Identifier *id : weak_names)
    if (Decl *d = lookup(id); d && (d->kind == DeclKind::Variable || d->kind == DeclKind::Function))
      static_cast<Entity *>(d)->attrs.weak = true;
  is_cxx ? finishUnitCXX() : finishUnit();
}
