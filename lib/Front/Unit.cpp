//===- Unit.cpp - Errors, and one file from its tokens to the client ------===//
#include "Front/Unit.h"
#include "Front/Parser.h"
#include "Front/References.h"
#include <sys/resource.h>

namespace lamvil::front {
void Errors::report(SourceLoc at, std::string text) {
  if (std::exchange(has_failed, true))
    return;
  if (!is_quiet)
    u->error(written(at), std::move(text));
  else if (u->rejection.keeps_error)
    u->rejection.error = std::move(text);
}

void Errors::note(SourceLoc at, std::string text) {
  const bool had_failed = has_failed;
  if (goOn()) {
    u->error(at, std::move(text));
    goOn();
  }
  has_failed = had_failed || u->diags.has_failed;
}

void Errors::unsupported(SourceLoc at, std::string feature) {
  // Also in a quiet context: what clang supports is no substitution failure.
  if (!std::exchange(has_failed, true))
    u->unsupported(at, std::move(feature));
}

bool Errors::isQuietInCXX() const { return is_quiet && u->options.lang.isCXX(); }

void Errors::silence() { has_failed = is_silent = true; }

void Errors::follow(SourceLoc at, std::string message) {
  if (u && u->hasErrors())
    silence();
  else
    report(at, std::move(message));
}

void Errors::follow(SourceLoc at, std::string message, Subjects about, bool is_lookup) {
  if (!has_failed && !is_quiet && u->hasErrors() && u->isAnyBroken(about, is_lookup))
    silence();
  else
    report(at, std::move(message));
}

bool Errors::goOn() {
  if (is_quiet || (u->diags.has_failed && !u->diags.goOn()))
    return false;
  has_failed = false;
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
      types(arena, options.target, options.unsigned_char), unit(unit), loud(this), global{Scope::Namespace} {
  types.has_noexcept_types = since(LangOptions::CXX17);
  if (!options.lang.isCXX() && since(LangOptions::C23))
    types.is_same_tag = [this](QualType a, QualType b) { return decls.isSameTag(a, b, /*is_anonymous=*/false); };
  pushed_attributes.push({});
  if (options.has_references)
    references = std::make_unique<References>(*this);
  client.prepare_name = [this](const Entity &e) { encoding.constraintsOf(e); };
  client.define_class = [this](const Record &r) { decls.complete(as<Class>(const_cast<Record &>(r))); };
  client.describe = [this](const Declaration &d) { return d.tree ? front::describe(*this, *d.tree, d.name) : ""; };
  client.find_definition = [this](const Function &f) {
    Fn &fn = as<Fn>(const_cast<Function &>(f));
    decls.typed(fn);
    readDefinitions(fn.tree);
    decls.update(fn);
  };
}

bool Unit::isAnyBroken(Subjects about, bool is_lookup) const {
  if (broken.empty() && (is_lookup || broken_classes.empty()))
    return false;
  return std::ranges::any_of(about, [&](const Subject &s) {
    const std::string text = s.type ? print(s.type) : std::string(s.name);
    // Also the names in the arguments of a template.
    for (size_t i = 0, end; i < text.size(); i = end + 1) {
      for (end = i; end != text.size() && isIdentifierBody(text[end]);)
        ++end;
      const std::string_view word = std::string_view(text).substr(i, end - i);
      if (end != i && (broken.contains(word) || (!is_lookup && broken_classes.contains(word))))
        return true;
    }
    return false;
  });
}

void Unit::error(SourceLoc loc, std::string message) {
  if (hasErrors() && message.find(unknown_type) != message.npos)
    return loud.silence();
  if (diags.has_failed)
    return;
  diags.error(loc, std::move(message));
  diags.addNotes(instantiationNotes());
}

Notes Unit::instantiationNotes() {
  Notes notes;
  const Request *r;
  for (const Decl *d = analyzed; d; d = r->by) {
    const Instance *instance;
    bool is_instance;
    const char *kind;
    if (d->kind == DeclKind::Record) {
      const auto &c = as<Class>(*d);
      r = &c.request, instance = c.instance, is_instance = Classes::isInTemplate(c);
      kind = instance && instance->from ? "template class" : "member class";
    } else if (d->kind == DeclKind::Function) {
      const auto &f = as<Fn>(*d);
      r = &f.request, instance = f.instance, is_instance = Classes::isInTemplate(f);
      kind = instance && instance->from ? "function template specialization" : "member function";
    } else {
      const auto &v = as<Var>(*d);
      const Class *const c = Templates::classAround(v.scope);
      r = &v.request, instance = v.instance;
      is_instance = instance ? !instance->is_explicit_specialization : c && Classes::isInTemplate(*c);
      kind = instance && instance->from ? "variable template specialization" : "static data member";
    }
    if (!is_instance || !r->loc)
      continue;
    const std::string name =
        hir::qualifiedName(*d) +
        (d->kind != DeclKind::Record && instance && instance->from ? hir::print(instance->args) : "");
    notes.push_back({r->loc, std::string("in instantiation of ") + kind + " '" + name + "' requested here"});
  }
  if (notes.size() > max_notes) {
    const auto first = notes.begin() + max_notes / 2, last = notes.end() - max_notes / 2;
    *first = {0, "(skipping " + std::to_string(last - first) + " contexts in backtrace)"};
    notes.erase(first + 1, last);
  }
  return notes;
}

void Unit::unsupported(SourceLoc loc, std::string feature) {
  // No other compiler takes a file with an error.
  if (diags.num_earlier && !diags.keeps_going)
    return loud.silence();
  diags.unsupported(loc, std::move(feature));
}

Unit::~Unit() {
  for (Function *f : with_bodies)
    delete std::exchange(f->body, nullptr);
}

void Unit::run() {
  if (!options.cursor.empty())
    cursor = std::ranges::find_if(tokens, [id = &identifiers.get(options.cursor)](const Token &t) {
      return t.is(Tok::Identifier) && t.ident == id;
    });
  builtins.addPredefined();
  if (options.lang.isCXX()) {
    builtins.declareOperatorsNew();
    templates.addBuiltinTemplates();
  }
  rlimit limit{};
  stack_begin = static_cast<const char *>(__builtin_frame_address(0));
  stack_size = getrlimit(RLIMIT_STACK, &limit) || limit.rlim_cur > (64 << 20) ? 7 << 20 : limit.rlim_cur / 8 * 7;
  Parser parser(*this);
  // See Preprocessor::endsAtCursor().
  if (cursor && cursor != tokens.begin() && cursor[-1].is(Tok::Hash))
    return parser.completeMacros();
  parser.run();
  if (!parser.hasStopped() && !cursor)
    finish();
  if (references)
    references->send();
  // Never accept what has no message by mistake.
  if (loud.is_silent && !diags.has_failed && !diags.num_earlier)
    diags.unsupported(0, "a declaration that failed without a message");
}
} // namespace lamvil::front
