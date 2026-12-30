//===- Unit.cpp - Errors, and one file from its tokens to the client ------===//
#include "Front/Unit.h"
#include "Front/Parser.h"
#include <sys/resource.h>

namespace lamvil::front {
void Errors::report(SourceLoc at, std::string text) {
  if (std::exchange(has_failed, true))
    return;
  if (is_quiet)
    return;
  // Something in the statement failed because of an error before.
  if (u->num_doubts != num_doubts)
    is_silent = true;
  else
    u->error(at && at == used_at ? written_at : at, std::move(text));
}

void Errors::note(SourceLoc at, std::string text) {
  const bool had_failed = has_failed;
  const unsigned old_doubts = num_doubts;
  if (goOn()) {
    u->error(at, std::move(text));
    goOn();
  }
  has_failed = had_failed || u->diags.has_failed, num_doubts = old_doubts;
}

void Errors::unsupported(SourceLoc at, std::string feature) {
  if (std::exchange(has_failed, true))
    return;
  if (!is_quiet)
    u->unsupported(at, std::move(feature));
}

void Errors::silence() {
  has_failed = is_silent = true;
  if (u && is_quiet)
    u->num_doubts += u->hasErrors();
}

void Errors::begin() { num_doubts = is_quiet ? 0 : u->num_doubts; }

void Errors::follow(SourceLoc at, std::string message) {
  if (u && u->hasErrors())
    silence();
  else
    report(at, std::move(message));
}

bool Errors::goOn() {
  if (is_quiet || (u->diags.has_failed && !u->diags.goOn()))
    return false;
  has_failed = false;
  begin();
  return true;
}

Attempt::Attempt(const Cx &outer) : state(outer.state), errors(outer.errors), cx(outer) {
  cx.errors = &errors;
  if (!state)
    return;
  num_nodes = state->body.nodes.size(), num_lists = state->body.lists.size();
  num_inits = state->pending_sizes.size(), num_temporaries = state->num_temporaries;
}

Attempt::~Attempt() {
  if (is_kept || !state)
    return;
  state->num_temporaries = num_temporaries;
  state->pending_sizes.resize(num_inits);
  // Others can have been read since.
  if (!state->is_shared)
    state->body.nodes.shrink(num_nodes), state->body.lists.shrink(num_lists);
}

Unit::Unit(const ParserOptions &options, Diagnostics &diags, Arena &arena, IdentifierTable &identifiers,
           const OwnedVec<Token> &tokens, Client &client, TranslationUnit &unit)
    : options(options), diags(diags), arena(arena), identifiers(identifiers), client(client), tokens(tokens),
      types(arena, options.target), unit(unit), loud(this), global{Scope::Namespace} {
  types.has_noexcept_types = since(LangOptions::CXX17);
  if (!options.lang.isCXX() && since(LangOptions::C23))
    types.is_same_tag = [this](QualType a, QualType b) { return decls.isSameTag(a, b, /*is_anonymous=*/false); };
  client.prepare_name = [this](const Entity &e) { encoding.constraintsOf(e); };
  client.define_class = [this](const Record &r) { decls.complete(static_cast<Class &>(const_cast<Record &>(r))); };
  client.find_definition = [this](const Function &f) {
    Fn &fn = static_cast<Fn &>(const_cast<Function &>(f));
    decls.typed(fn);
    readDefinitions(fn.tree);
    decls.update(fn);
  };
}

// The type of an expression with an error, or a name in the quotes that is broken, if the message says that something
// is missing or does not fit: it can be the declaration with the error.
bool Unit::follows(std::string_view message) const {
  if (message.find("<dependent type>") != message.npos)
    return true;
  constexpr std::string_view beginnings[] = {
      "no matching",     "no suitable",     "no member named", "no type named",
      "call to ",        "calling a ",      "out-of-line",     "explicit instantiation of '",
      "unexpected type", "too few template"};
  if ((broken.empty() && broken_classes.empty()) ||
      std::ranges::none_of(beginnings, [&](std::string_view s) { return message.starts_with(s); }))
    return false;
  const bool is_lookup = message.starts_with("no member named") || message.starts_with("no type named");
  bool is_quoted = false;
  for (size_t i = 0; i != message.size();) {
    is_quoted ^= message[i] == '\'';
    size_t end = i;
    while (end != message.size() && isIdentifierBody(message[end]))
      ++end;
    if (end == i) {
      ++i;
      continue;
    }
    const std::string_view word = message.substr(i, end - i);
    if (is_quoted && (broken.contains(word) || (!is_lookup && broken_classes.contains(word))))
      return true;
    i = end;
  }
  return false;
}

void Unit::error(SourceLoc loc, std::string message, bool may_follow) {
  if (may_follow && hasErrors() && follows(message))
    return loud.silence();
  diags.error(loc, std::move(message));
}

void Unit::unsupported(SourceLoc loc, std::string feature) {
  // No other compiler takes a file with an error.
  if (diags.num_earlier)
    return loud.silence();
  diags.unsupported(loc, std::move(feature));
}

Unit::~Unit() = default;

void Unit::run() {
  addBuiltins(identifiers);
  builtins.addPredefined();
  builtins.declareOperatorsNew();
  templates.addBuiltinTemplates();
  rlimit limit{};
  stack_begin = static_cast<const char *>(__builtin_frame_address(0));
  stack_size = getrlimit(RLIMIT_STACK, &limit) || limit.rlim_cur > (64 << 20) ? 7 << 20 : limit.rlim_cur / 8 * 7;
  Parser parser(*this);
  parser.run();
  if (!parser.hasStopped())
    finish();
  // Never accept what has no message by mistake.
  if (loud.is_silent && !diags.has_failed && !diags.num_earlier)
    diags.unsupported(0, "a declaration that failed without a message");
}
} // namespace lamvil::front
