//===- DeclarationChecks.cpp - Rules of C++ for declarations --------------===//
#include "Parse/Parser.h"

namespace lamvil {
using namespace hir;

// An error behind which the parser goes on where it is. Returns whether it may.
bool Parser::complain(SourceLoc loc, std::string message) {
  const Token *const here = t;
  if (failed())
    return false;
  fail(loc, std::move(message));
  return goOnAt(here);
}

bool Parser::goOnAt(const Token *here) {
  if (trial_depth || !diags.goOn())
    return false;
  is_fatal = false;
  t = here;
  return true;
}

static std::string quoted(const Identifier *name) { return "'" + std::string(name->name) + "'"; }

// const, & and the like behind the parameters, or an empty string.
static std::string qualifiersOf(QualType f) {
  std::string s;
  auto add = [&](const char *word) { s += (s.empty() ? "" : " ") + std::string(word); };
  if (f->method_quals & QualType::Const)
    add("const");
  if (f->method_quals & QualType::Volatile)
    add("volatile");
  if (f->method_quals & QualType::Restrict)
    add("__restrict");
  if (f->ref_qualifier)
    add(f->ref_qualifier == 1 ? "&" : "&&");
  return s;
}

// The class that a declaration here is a member of, or null.
Record *Parser::ownerOf(const DeclSpec &spec, const Declarator &d) const {
  const bool is_qualified = d.id && d.id->is_qualified;
  if (!is_qualified && (spec.is_friend || isBlockScope()))
    return nullptr;
  const DeclScope *s = is_qualified ? d.id->scope : names;
  while (s && s->kind == DeclScope::Template)
    s = s->parent;
  return s && s->kind == DeclScope::Class ? static_cast<Record *>(s->owner) : nullptr;
}

static std::string tagOf(QualType type) {
  return !type->isRecord()                ? "enum"
         : type->record->is_union         ? "union"
         : type->record->is_class_keyword ? "class"
                                          : "struct";
}

// A class or enumeration that is declared here cannot have the name of one that a using-declaration brings.
bool Parser::checkTagName(const Identifier *name, SourceLoc loc) {
  for (Decl *o = isBlockScope() ? lookupInScope(name) : find(*names, name); o; o = o->next)
    if (o->kind == DeclKind::Using && !o->is_injected && isTypeLikeDecl(o) && targetOf(o)->kind != DeclKind::Template)
      return failTo(loc, "declaration conflicts with target of using declaration already in scope");
  return checkNameOfClass(name, loc);
}

// A declaration that has specifiers only.
bool Parser::checkEmptyDeclaration(const DeclSpec &spec) {
  const DeclScope *home = names;
  while (home->kind == DeclScope::Template)
    home = home->parent;
  const bool is_member = home->kind == DeclScope::Class && !isBlockScope();
  const char *const constant = spec.is_constexpr   ? "constexpr"
                               : spec.is_consteval ? "consteval"
                               : spec.is_constinit ? "constinit"
                                                   : nullptr;
  if (spec.is_friend && !is_member && !complain(spec.loc, "'friend' used outside of class"))
    return false;
  if (spec.is_friend && spec.defines_type && is_member &&
      !complain(spec.loc, "cannot define a type in a friend declaration"))
    return false;
  if (constant &&
      !complain(spec.loc,
                spec.declares_type
                    ? tagOf(spec.type) + " cannot be marked " + constant
                    : constant + std::string(is_cxx ? " can only be used in variable and function declarations"
                                                    : " can only be used in variable declarations")))
    return false;
  if (spec.is_inline && !complain(spec.loc, std::string("'inline' can only appear on functions") +
                                                (is_cxx ? " and non-local variables" : "")))
    return false;
  if ((spec.is_virtual || spec.is_explicit) &&
      !complain(spec.loc, std::string(spec.is_virtual ? "'virtual'" : "'explicit'") +
                              " can only appear on non-static member functions"))
    return false;
  return !spec.is_mutable || complain(spec.loc, "'mutable' can only be applied to member variables");
}

// Specifiers that only functions, or only members, have. What is wrong is taken out of `spec`.
bool Parser::checkSpecifiers(DeclSpec &spec, const Declarator &d) {
  const bool is_function = d.type->isFunction(), is_qualified = d.id && d.id->is_qualified;
  const Record *const owner = ownerOf(spec, d);
  const FunctionKind kind = d.id ? d.id->function_kind : FunctionKind::Plain;
  const bool is_member = owner && !is_qualified;
  const DeclScope *home = names;
  while (home->kind == DeclScope::Template)
    home = home->parent;
  auto wrong = [&](bool &flag, std::string message) {
    flag = false;
    return complain(spec.loc, std::move(message));
  };
  bool other = true;
  if (spec.is_friend && home->kind != DeclScope::Class && !wrong(spec.is_friend, "'friend' used outside of class"))
    return false;
  if (spec.is_virtual) {
    const char *const message =
        spec.is_friend                                   ? "'virtual' is invalid in friend declarations"
        : is_function && is_qualified                    ? "'virtual' can only be specified inside the class definition"
        : is_member && kind == FunctionKind::Constructor ? "constructor cannot be declared 'virtual'"
        : !is_function || !is_member || spec.storage == Storage::Static
            ? "'virtual' can only appear on non-static member functions"
        : owner->is_union ? "unions cannot have virtual functions"
        : spec.is_constexpr && options.lang.standard < LangOptions::CXX20 && !at(Tok::Equal) && !owner->instance
            ? "virtual function cannot be constexpr"
            : nullptr;
    if (message && !wrong(spec.is_virtual, message))
      return false;
  }
  if (spec.is_explicit) {
    const char *const message = !is_function ? "'explicit' can only appear on non-static member functions"
                                : !is_member ? "'explicit' can only be specified inside the class definition"
                                : kind != FunctionKind::Constructor && kind != FunctionKind::Conversion
                                    ? "'explicit' can only be applied to a constructor or conversion function"
                                    : nullptr;
    if (message && !wrong(spec.is_explicit, message))
      return false;
  }
  if (spec.is_mutable) {
    const char *const message = is_function             ? "'mutable' cannot be applied to functions"
                                : !is_member            ? "'mutable' can only be applied to member variables"
                                : d.type->isReference() ? "'mutable' cannot be applied to references"
                                : isTopConst(d.type)    ? "'mutable' and 'const' cannot be mixed"
                                                        : nullptr;
    if (message && !wrong(spec.is_mutable, message))
      return false;
  }
  if (spec.storage != Storage::None && spec.storage != Storage::Static && spec.storage != Storage::Typedef &&
      is_member && !wrong(other, "storage class specified for a member declaration"))
    return false;
  if (spec.is_friend && spec.storage != Storage::None && is_function &&
      !wrong(other, std::string("'") + (spec.storage == Storage::Static ? "static" : "extern") +
                        "' is invalid in friend declarations"))
    return false;
  if (spec.is_thread && (is_function || (is_member && spec.storage != Storage::Static)) &&
      !wrong(spec.is_thread, "'thread_local' is only allowed on variable declarations"))
    return false;
  if (spec.is_thread && !spec.may_run_code && !is_function && !is_member && !is_qualified && isBlockScope() &&
      spec.storage != Storage::Static && spec.storage != Storage::Extern &&
      !wrong(spec.is_thread, "'" + std::string(spec.thread_keyword) + "' variables must have global storage"))
    return false;
  if (spec.is_constinit && !is_function && !is_member && !is_qualified && isBlockScope() && !spec.is_thread &&
      spec.storage != Storage::Static && spec.storage != Storage::Extern &&
      !wrong(spec.is_constinit, "local variable cannot be declared 'constinit'"))
    return false;
  return !spec.is_inline || is_member || is_qualified || spec.is_friend || !isBlockScope() ||
         wrong(spec.is_inline, "inline declaration of " + quoted(d.name) + " not allowed in block scope");
}

// Whether the operator can have one operand, or two.
static std::pair<bool, bool> operandsOf(Tok op) {
  switch (op) {
  case Tok::Tilde:
  case Tok::Exclaim:
  case Tok::Arrow:
    return {true, false};
  case Tok::Plus:
  case Tok::Minus:
  case Tok::Star:
  case Tok::Amp:
  case Tok::PlusPlus:
  case Tok::MinusMinus:
    return {true, true};
  default:
    return {false, true};
  }
}

// operator new and operator delete.
bool Parser::checkAllocation(const DeclSpec &spec, const Declarator &d, const Record *owner, bool is_template) {
  const std::string name = quoted(d.name);
  const bool is_new = d.id->op == Tok::New;
  const std::span<const QualType> params = d.type->params;
  if (!owner && !spec.is_friend && !isBlockScope()) {
    const DeclScope *home = d.id->is_qualified ? d.id->scope : names;
    while (home->parent && (home->kind == DeclScope::Template || !home->owner))
      home = home->parent;
    if (home->kind == DeclScope::Namespace && home->owner)
      return complain(d.loc, name + " cannot be declared inside a namespace");
    if (spec.storage == Storage::Static)
      return complain(d.loc, name + " cannot be declared static in global scope");
  }
  const QualType result = d.type.element();
  if (is_new ? !result->isPointer() || !result.element()->isVoid() || result.element().quals() : !result->isVoid())
    return complain(
        d.loc, name + (result->is_dependent ? " cannot have a dependent return type; use '" : " must return type '") +
                   (is_new ? "void *'" : "void'") + (result->is_dependent ? " instead" : ""));
  if (is_template && params.size() < 2)
    return complain(d.loc, name + " template must have at least two parameters");
  if (params.empty())
    return complain(d.loc, name + " must have at least one parameter");
  const QualType first = params[0];
  if (is_new && !isSame(first, types.sizeType()))
    return complain(d.loc, name + (first->is_dependent
                                       ? " cannot take a dependent type as its 1st parameter; use size_t ('unsigned "
                                         "long') instead"
                                       : " takes type size_t ('unsigned long') as 1st parameter"));
  if (is_new && !d.params.empty() && d.params[0]->default_token)
    return complain(d.loc, "parameter of " + name + " cannot have a default argument");
  // C++20: void operator delete(C *, std::destroying_delete_t).
  const bool is_destroying = owner && params.size() > 1 && first->isPointer() && first.element()->isRecord() &&
                             first.element()->record == owner && params[1]->isRecord() && params[1]->record->name &&
                             params[1]->record->name->name == "destroying_delete_t";
  if (!is_new && !is_destroying && (!first->isPointer() || !first.element()->isVoid() || first.element().quals()) &&
      !first->is_dependent)
    return complain(d.loc, "1st parameter of " + name + " must have type 'void *'");
  return true;
}

bool Parser::checkOperator(const DeclSpec &spec, const Declarator &d, const Record *owner) {
  const Tok op = d.id->op;
  const std::string name = "overloaded " + quoted(d.name);
  const std::span<const QualType> params = d.type->params;
  const bool is_call = op == Tok::LParen, is_subscript = op == Tok::LBracket;
  const bool is_cxx23 = options.lang.standard >= LangOptions::CXX23;
  const bool has_object = !d.params.empty() && d.params[0]->is_object;
  auto is_pack = [](QualType p) { return p->kind == TypeKind::PackExpansion; };
  auto is_own = [&](QualType p) {
    if (p->isReference())
      p = p.element();
    return p->isRecord() || p->isEnum() || p->is_dependent || is_pack(p) || containsAuto(p);
  };
  if (owner && spec.storage == Storage::Static && !is_call && !is_subscript)
    return complain(d.loc, name + " cannot be a static member function");
  if (!owner && !std::any_of(params.begin(), params.end(), is_own))
    return complain(d.loc, name + " must have at least one parameter of class or enumeration type");
  if (!is_call && !(is_subscript && is_cxx23))
    for (const Variable *p : d.params)
      if (p->default_token &&
          !complain(p->loc, is_subscript ? name + " cannot have a defaulted parameter before C++23"
                                         : "parameter of " + name + " cannot have a default argument"))
        return false;
  if (!owner && (op == Tok::Equal || is_call || is_subscript || op == Tok::Arrow))
    return complain(d.loc, name + " must be a non-static member function");
  if (is_call || std::any_of(params.begin(), params.end(), is_pack))
    return true;
  const size_t count = params.size() + (owner && !has_object);
  if (is_subscript) {
    if (count != 2 && !is_cxx23)
      return complain(d.loc, name + " cannot have " + (count < 2 ? "no" : "more than one") + " parameter before C++23");
    return true;
  }
  const auto [is_unary, is_binary] = operandsOf(op);
  if (!(is_unary && count == 1) && !(is_binary && count == 2))
    return complain(d.loc, name + " must be " +
                               (is_unary && is_binary ? "a unary or binary"
                                : is_unary            ? "a unary"
                                                      : "a binary") +
                               " operator (has " + std::to_string(count) + " parameter" + (count == 1 ? ")" : "s)"));
  if (d.type->is_variadic)
    return complain(d.loc, name + " cannot be variadic");
  if ((op == Tok::PlusPlus || op == Tok::MinusMinus) && count == 2 && !params.back()->is_dependent &&
      params.back()->kind != TypeKind::Int)
    return complain(d.loc, std::string("parameter of overloaded post-") +
                               (op == Tok::PlusPlus ? "increment" : "decrement") +
                               " operator must have type 'int' (not '" + print(params.back()) + "')");
  return true;
}

// operator""_x. `list`: the parameters of the template, or null.
bool Parser::checkLiteralOperator(const DeclSpec &spec, const Declarator &d, const TemplateParams *list) {
  const std::span<const QualType> params = d.type->params;
  if (ownerOf(spec, d) || (isBlockScope() && !spec.is_friend))
    return complain(d.loc, "literal operator " + quoted(d.name) + " must be in a namespace or global scope");
  if (is_extern_c)
    return complain(d.loc, "literal operator must have C++ linkage");
  if (list) {
    if (!params.empty())
      return complain(d.loc, "literal operator template cannot have any parameters");
    const TemplateParams &l = *list;
    const bool is_text = l.size() == 1 && l[0].kind == TemplateParam::Value &&
                         (l[0].is_pack ? l[0].type->kind == TypeKind::Char
                                       : options.lang.standard >= LangOptions::CXX20 && !l[0].type->isBuiltinInteger());
    const bool is_typed = l.size() == 2 && l[0].kind == TemplateParam::Type && !l[0].is_pack &&
                          l[1].kind == TemplateParam::Value && l[1].is_pack && l[1].type->is_dependent;
    return is_text || is_typed ||
           complain(d.loc,
                    "template parameter list for literal operator must be either 'char...' or 'typename T, T...'");
  }
  auto is_character = [](QualType p) {
    return p->kind == TypeKind::Char || p->kind == TypeKind::WChar || p->kind == TypeKind::Char8 ||
           p->kind == TypeKind::Char16 || p->kind == TypeKind::Char32;
  };
  auto is_text = [&](QualType p) {
    return p->isPointer() && p.element().quals() == QualType::Const && is_character(p.element());
  };
  auto wrong = [&](size_t i, const char *instead) {
    return complain(d.params.size() > i ? d.params[i]->loc : d.loc,
                    "invalid literal operator parameter type '" + print(params[i]) + "'" +
                        (instead ? std::string(", did you mean '") + instead + "'?" : ""));
  };
  if (params.empty() || params.size() > 2)
    return complain(d.loc, "non-template literal operator must have one or two parameters");
  const QualType first = params[0];
  if (params.size() == 2) {
    if (!is_text(first))
      return wrong(0, "const char *");
    if (!isSame(params[1], types.sizeType()))
      return wrong(1, "unsigned long");
  } else if (first->isPointer()) {
    if (!is_text(first) || first.element()->kind != TypeKind::Char)
      return wrong(0, "const char *");
  } else if (first->kind != TypeKind::ULongLong && first->kind != types.get(TypeKind::LongDouble)->kind &&
             !is_character(first)) {
    return wrong(0, first->isBuiltinInteger() ? "unsigned long long" : first->isArithmetic() ? "long double" : nullptr);
  }
  for (const Variable *p : d.params)
    if (p->default_token)
      return complain(p->loc, "literal operator cannot have a default argument");
  return true;
}

bool Parser::checkMain(const DeclSpec &spec, const Declarator &d, const TemplateParams *list) {
  const DeclScope *home = d.id && d.id->is_qualified ? d.id->scope : isBlockScope() ? &enclosingNamespace() : names;
  while (home->kind == DeclScope::Template)
    home = home->parent;
  if (home != &global_names)
    return true;
  if (list)
    return complain(d.loc, "'main' cannot be a template");
  const char *const word = spec.is_consteval                 ? "consteval"
                           : spec.is_constexpr               ? "constexpr"
                           : spec.is_inline                  ? "inline"
                           : spec.storage == Storage::Static ? "static"
                                                             : nullptr;
  if (word && !complain(spec.loc, std::string("'main' is not allowed to be declared ") + word))
    return false;
  return d.type.element()->kind == TypeKind::Int || d.type.element()->isAuto() ||
         complain(d.loc, "'main' must return 'int'");
}

// What a declaration of a function may not say. `list`: the parameters of the template, or null.
bool Parser::checkFunction(DeclSpec &spec, const Declarator &d, const TemplateParams *list) {
  spec.place = "the result type of a function";
  if (spec.defines_type && !checkMayDefine(spec, spec.type, spec.loc))
    return false;
  const FunctionKind kind = d.id ? d.id->function_kind : FunctionKind::Plain;
  const Record *const owner = ownerOf(spec, d);
  const bool is_static = spec.storage == Storage::Static;
  const bool is_structor = kind == FunctionKind::Constructor || kind == FunctionKind::Destructor;
  for (const Attributes *a : {static_cast<const Attributes *>(&spec.attrs), &d.attrs})
    if (!rejectAlignas(*a, "only applies to variables, data members and tag types"))
      return false;
  if (is_structor) {
    const std::string what = kind == FunctionKind::Constructor ? "constructor" : "destructor";
    if (spec.is_friend && !d.id->is_qualified)
      return complain(d.loc, "must use a qualified name when declaring a " + what + " as a friend");
    if (is_static && !complain(d.loc, what + " cannot be declared 'static'"))
      return false;
    if (d.type->method_quals &&
        !complain(d.loc, "'" + qualifiersOf(types.method(d.type, d.type->method_quals, 0, false)) +
                             "' qualifier is not allowed on a " + what))
      return false;
    if (d.type->ref_qualifier &&
        !complain(d.loc, std::string("ref-qualifier '") + (d.type->ref_qualifier == 1 ? "&" : "&&") +
                             "' is not allowed on a " + what))
      return false;
    if (kind == FunctionKind::Destructor && (!d.type->params.empty() || d.type->is_variadic))
      return complain(d.loc, "destructor cannot have any parameters");
  } else if ((d.type->method_quals || d.type->ref_qualifier) && (!owner || is_static)) {
    if (!complain(d.loc, std::string(owner ? "static " : "non-") + "member function cannot have '" +
                             qualifiersOf(d.type) + "' qualifier"))
      return false;
  }
  if (list && spec.is_virtual && !complain(spec.loc, "'virtual' cannot be specified on member function templates"))
    return false;
  if (list)
    spec.is_virtual = false;
  if (!checkSpecifiers(spec, d))
    return false;
  if (kind == FunctionKind::Conversion) {
    if ((!owner && !spec.is_friend) || is_static)
      return complain(d.loc, "conversion function must be a non-static member function");
    if (spec.is_friend && !d.id->is_qualified)
      return complain(d.loc, "must use a qualified name when declaring a conversion operator as a friend");
    if (d.type->params.size() > (!d.params.empty() && d.params[0]->is_object) || d.type->is_variadic)
      return complain(d.loc, "conversion function cannot have any parameters");
  }
  if (kind == FunctionKind::Plain && !owner && d.name->name == "main" && !is_extern_c && !checkMain(spec, d, list))
    return false;
  if (kind == FunctionKind::Literal)
    return checkLiteralOperator(spec, d, list);
  if (kind == FunctionKind::Operator)
    return d.id->op == Tok::New || d.id->op == Tok::Delete ? checkAllocation(spec, d, owner, list)
                                                           : checkOperator(spec, d, owner);
  return true;
}

// Each parameter behind one with a default argument needs one, too.
bool Parser::checkDefaultArguments(const Function &f) {
  bool has_default = false;
  for (const Variable *p : f.params) {
    has_default |= p->default_token != 0;
    if (has_default && !p->default_token && !p->is_pack_element && p->type->kind != TypeKind::PackExpansion)
      return complain(p->loc, "missing default argument on parameter" + (p->name ? " " + quoted(p->name) : ""));
  }
  return true;
}

// `message`: null if the parameters are not those of a function that is declared.
bool Parser::checkNoDefaultArguments(std::span<Variable *const> params, const char *message) {
  if (!message)
    message = "default arguments can only be specified for parameters in a function declaration";
  for (Variable *p : params)
    if (std::exchange(p->default_token, 0) && !trial_depth && !complain(p->loc, message))
      return false;
  return true;
}

// Whether the block around the local class, or a class around it, declares the function.
bool Parser::isFriendOfBlock(const Identifier *name, const Record &owner) {
  const Record *r = &owner;
  for (const DeclScope *s = owner.members.parent; s && s->kind != DeclScope::Namespace; s = s->parent)
    if (s->kind == DeclScope::Class) {
      if (find(*s, name))
        return true;
      r = static_cast<const Record *>(s->owner);
    }
  const auto *d = static_cast<const Decl *>(name->decl);
  return d && d->depth == r->members.depth && isFunctionLike(d);
}

// The parser is behind the declarator, `f` is what it declares.
bool Parser::checkFriendFunction(const Declarator &d, const Function &f, const Record &owner) {
  const bool is_definition = at(Tok::LBrace);
  if (is_definition && d.id && d.id->has_args)
    return failTo(d.loc, "friend function specialization cannot be defined");
  if (is_definition && d.id && d.id->is_qualified) {
    const DeclScope *scope = d.id->scope;
    return failTo(d.loc, "friend function definition cannot be qualified with '" +
                             (scope && scope->owner ? std::string(scope->owner->name->name) : "::") + "'");
  }
  if (is_definition && owner.is_local)
    return failTo(d.loc, "cannot define friend function in a local class definition");
  if (owner.is_local && !(d.id && d.id->is_qualified) && !isFriendOfBlock(d.name, owner))
    return complain(d.loc, f.first_loc == d.loc
                               ? "cannot define friend function in a local class definition"
                               : "cannot define friend function " + quoted(d.name) +
                                     " in a local class definition; did you mean '::" + qualifiedName(f) + "'?");
  if (std::ranges::none_of(d.params, [](const Variable *p) { return p->default_token; }))
    return true;
  if (f.first_loc != d.loc)
    return complain(d.loc, "friend declaration specifying a default argument must be the only declaration");
  return is_definition || complain(d.loc, "friend declaration specifying a default argument must be a definition");
}

std::string Parser::nameOf(SpecialMember kind) {
  const bool is_copy = kind == SpecialMember::CopyConstructor || kind == SpecialMember::CopyAssignment;
  return std::string(kind == SpecialMember::DefaultConstructor ? "default"
                     : is_copy                                 ? "copy"
                                                               : "move") +
         (assigns(kind) ? " assignment operator" : " constructor");
}

// "= default" for a special member function: its type is that of the implicit one, or it is deleted.
bool Parser::checkDefaulted(Function &f, bool is_first) {
  const SpecialMember kind = f.special;
  if (kind == SpecialMember::None || kind == SpecialMember::Destructor)
    return true;
  const bool is_copy = kind == SpecialMember::CopyConstructor || kind == SpecialMember::CopyAssignment;
  const bool is_assignment = kind == SpecialMember::CopyAssignment || kind == SpecialMember::MoveAssignment;
  const std::string what = nameOf(kind);
  const bool may_delete = is_first && options.lang.standard >= LangOptions::CXX20;
  auto mismatch = [&](std::string message) {
    if (may_delete)
      return f.is_deleted = true;
    return complain(f.loc, std::move(message));
  };
  if (kind == SpecialMember::DefaultConstructor ? !f.params.empty() : f.params.size() != 1)
    return complain(f.loc, "an explicitly-defaulted " + what + " cannot have default arguments");
  if (kind == SpecialMember::DefaultConstructor)
    return true;
  const QualType self = f.parent->type;
  if (is_assignment && !isSame(f.type.element(), types.referenceTo(self, false)) &&
      !complain(f.loc, "explicitly-defaulted " + what + " must return '" + print(self) + " &'"))
    return false;
  if (is_assignment && f.type->method_quals &&
      !mismatch("an explicitly-defaulted " + what + " may not have 'const' or 'volatile' qualifiers"))
    return false;
  const QualType param = f.type->params[0];
  if (!param->isReference())
    return complain(f.loc, "the parameter for an explicitly-defaulted " + what + " must be an lvalue reference type");
  if (param.element().isVolatile())
    return mismatch("the parameter for an explicitly-defaulted " + what + " may not be volatile");
  return is_copy || !param.element().isConst() ||
         mismatch("the parameter for an explicitly-defaulted " + what + " may not be const");
}

// Whether two conditions behind noexcept have the same words.
bool Parser::isSameCondition(uint32_t a, uint32_t b) const {
  const Token *p = &tokens[a], *q = &tokens[b];
  for (const Token *const end = &tokens[p[-1].match]; p != end; ++p, ++q)
    if (p->kind != q->kind || spellingOf(*p) != spellingOf(*q))
      return false;
  return q == &tokens[tokens[b - 1].match];
}

// The declaration `d` of the function that is known has the same exception specification.
bool Parser::checkExceptions(Function &f, const Declarator &d) {
  const bool says_nothing = !d.type.isNoexcept() && !d.noexcept_token && !d.may_throw;
  const bool is_implicit = f.function_kind == FunctionKind::Destructor || (f.op == Tok::Delete && d.id);
  if (f.attrs.nothrow || d.attrs.nothrow || (says_nothing && is_implicit) || options.lang.standard < LangOptions::CXX11)
    return true;
  if (f.type.isNoexcept() ? d.type.isNoexcept() : says_nothing && !f.noexcept_token)
    return true;
  if (f.noexcept_token && d.noexcept_token && isSameCondition(f.noexcept_token, d.noexcept_token))
    return true;
  const bool was = isNoexcept(f) || (f.op == Tok::Delete && d.id && !f.is_exception_known);
  bool is = d.type.isNoexcept();
  if (d.noexcept_token && !failed()) {
    Function other(f);
    other.type = d.type, other.loc = d.loc;
    other.params = arena.copy(std::span<Variable *const>(d.params));
    other.noexcept_token = d.noexcept_token;
    // The condition of a friend may name what the class declares later.
    if (names->kind == DeclScope::Class && !d.id) {
      other.body_scope = names;
      return friend_conditions.emplace_back(&f, other), true;
    }
    is = isNoexcept(other);
  }
  if (failed() || was == is)
    return !failed();
  // The headers of the system may say more than a program that declares the same.
  if (says_nothing && f.is_extern_c && (d.name->builtin || diags.sources.isSystem(f.first_loc)))
    return true;
  return complain(d.loc, says_nothing ? quoted(d.name) + " is missing exception specification 'noexcept'"
                                      : "exception specification in declaration does not match previous declaration");
}

// All declarations of a function say constexpr, or consteval, or neither.
bool Parser::checkConstexpr(const Function &f, const DeclSpec &spec, const Declarator &d) {
  auto kindOf = [](bool is_constexpr, bool is_consteval) {
    return is_consteval ? "consteval" : is_constexpr ? "constexpr" : "non-constexpr";
  };
  const std::string_view was = kindOf(f.is_constexpr, f.is_consteval),
                         is = kindOf(spec.is_constexpr, spec.is_consteval);
  // The compiler has declared builtin functions itself.
  if (was == is || f.is_implicit || f.is_defaulted || !d.name)
    return true;
  return complain(d.loc,
                  std::string(is) + " declaration of '" + nameOf(f) + "' follows " + std::string(was) + " declaration");
}

// `tmpl` redeclares the template `known`.
bool Parser::checkExceptions(const Template &known, const Template &tmpl, const Declarator &d) {
  const Function &f = *known.function;
  const uint32_t was = f.noexcept_token, is = d.noexcept_token;
  auto textOfCondition = [&](uint32_t token, TemplateParams params) {
    return textWithNumbers(&tokens[token], &tokens[tokens[token - 1].match], params);
  };
  if (options.lang.standard < LangOptions::CXX11 || (f.type.isNoexcept() == d.type.isNoexcept() && !was && !is) ||
      (was && is && textOfCondition(was, known.params) == textOfCondition(is, tmpl.params)))
    return true;
  if (d.type.isNoexcept() || is || d.may_throw)
    return complain(d.loc, "exception specification in declaration does not match previous declaration");
  std::string condition;
  if (was)
    condition = "(" + textOfCondition(was, {}), condition.back() = ')';
  return complain(d.loc, quoted(d.name) + " is missing exception specification 'noexcept" + condition + "'");
}

// Each virtual function of a virtual base has one function that overrides all others.
void Parser::checkFinalOverriders(const Record &r) {
  auto visit = [&](auto &self, const Record &c, uint64_t offset) -> void {
    for (const Function *f : c.virtual_functions)
      if (f->parent == &c && !failed() && finalOverrider(r, *f, {&c, offset}).is_ambiguous)
        complain(r.loc, "virtual function '" + print(c.type) + "::" + nameOf(*f) +
                            "' has more than one final overrider in '" + print(r.type) + "'");
    for (const BaseClass &b : c.bases)
      if (!b.is_virtual)
        self(self, *b.record, offset + b.offset);
  };
  for (const VirtualBase &b : r.virtual_bases)
    visit(visit, *b.record, b.offset);
}

// At the end of the file: a function throws no more than the one that it overrides.
void Parser::checkOverriders() {
  for (size_t i = 0; i != overriders.size() && !failed(); ++i) {
    const auto [f, g] = overriders[i];
    Recovery recovery(*this);
    if (f->is_deleted != g->is_deleted)
      complain(f->loc, std::string(f->is_deleted ? "deleted" : "non-deleted") + " function '" +
                           (f->function_kind == FunctionKind::Destructor ? "~" : "") + nameOf(*f) +
                           "' cannot override a " + (g->is_deleted ? "deleted" : "non-deleted") + " function");
    else if (!f->is_deleted && isNoexcept(*g) && !failed() && !isNoexcept(*f) && !failed())
      complain(f->loc, "exception specification of overriding function is more lax than base version");
    if (failed())
      recovery.recover(/*stays=*/true);
  }
  overriders.clear();
  for (size_t i = 0; i != friend_conditions.size() && !failed(); ++i) {
    const auto [f, other] = friend_conditions[i];
    Recovery recovery(*this);
    if (isNoexcept(*f) != isNoexcept(other) && !failed())
      complain(other.loc, "exception specification in declaration does not match previous declaration");
    if (failed())
      recovery.recover(/*stays=*/true);
  }
  friend_conditions.clear();
}

// The initializer of a static data member in its class.
// Members other than functions cannot have the name of their class.
bool Parser::checkNameOfClass(const Identifier *name, SourceLoc loc) {
  const DeclScope &scope = *outerDeclScope(names);
  if (!name || isBlockScope() || scope.kind != DeclScope::Class)
    return true;
  const auto &r = *static_cast<const Record *>(scope.owner);
  return r.name != name || complain(loc, "member " + quoted(name) + " has the same name as its class");
}

// Whether members that differ only in "static" or in having a qualifier & or && are among the functions from `first`.
bool Parser::checkOverload(const Function &f, const Decl *first) {
  if (f.requires_token || f.hasExplicitObject())
    return true;
  for (const Decl *d = first; d; d = d->next) {
    if (d->kind != DeclKind::Function || d == &f)
      continue;
    const auto &g = static_cast<const Function &>(*d);
    const bool differs = g.is_static_member != f.is_static_member || !g.type->ref_qualifier != !f.type->ref_qualifier;
    if (!differs || g.function_kind != f.function_kind || g.requires_token || g.hasExplicitObject() || g.inherited ||
        g.type->is_variadic != f.type->is_variadic ||
        !std::ranges::equal(g.type->params, f.type->params,
                            [](QualType a, QualType b) { return a->canonical == b->canonical; }) ||
        (f.function_kind == FunctionKind::Conversion && !isSame(f.type.element(), g.type.element())))
      continue;
    if (g.is_static_member != f.is_static_member)
      return complain(f.loc,
                      "static and non-static member functions with the same parameter types cannot be overloaded");
    if (g.type->method_quals != f.type->method_quals)
      continue;
    auto with = [](const Function &h) {
      return h.type->ref_qualifier ? "with ref-qualifier '" + std::string(h.type->ref_qualifier == 2 ? "&&" : "&") + "'"
                                   : std::string("without a ref-qualifier");
    };
    return complain(f.loc, "cannot overload a member function " + with(g) + " with a member function " + with(f));
  }
  return true;
}

// The declaration that a using-declaration names in this scope. `q`: how.
bool Parser::checkUsing(const QualifiedName &q, SourceLoc loc) {
  const Decl *const target = targetOf(q.decl);
  if (q.has_args)
    return complain(loc, "using declaration cannot refer to a template specialization");
  if (target->kind == DeclKind::Namespace)
    return complain(loc, "using declaration cannot refer to a namespace");
  const bool is_member = q.scope && q.scope->kind == DeclScope::Class;
  const bool is_class = !isBlockScope() && names->kind == DeclScope::Class;
  if (target->kind == DeclKind::EnumConstant)
    return options.lang.standard >= LangOptions::CXX20 || is_member == is_class ||
           complain(loc, "using declaration cannot refer to class member");
  if (is_member && !is_class)
    return complain(loc, "using declaration cannot refer to class member");
  if (is_class && !is_member)
    return complain(loc, "using declaration in class refers into '" +
                             (q.scope->owner ? qualifiedName(*q.scope->owner) : "::") + "', which is not a class");
  if (!is_class)
    return true;
  const auto &r = *static_cast<const Record *>(names->owner), &base = *static_cast<const Record *>(q.scope->owner);
  if (!isDerivedFrom(r, base))
    return complain(loc, "using declaration refers into '" + print(base.type) + "', which is not a base class of '" +
                             print(r.type) + "'");
  for (const Decl *d = q.decl; d; d = d->next)
    if (!d->is_hidden && !checkAccess(*d, loc))
      return false;
  return true;
}

// Whether `target`, which a using-declaration names, and the declarations of the scope from `first` can have one name.
bool Parser::checkConflicts(Decl *first, Decl *target, SourceLoc loc) {
  const Decl *const named = targetOf(target);
  const QualType type = typeOfDecl(target);
  const bool is_class = !isBlockScope() && names->kind == DeclScope::Class;
  for (Decl *d = first; d; d = d->next) {
    const Decl *const other = targetOf(d);
    if (other == named || d->is_hidden || d->is_injected)
      continue;
    const QualType other_type = typeOfDecl(d);
    bool conflicts = false;
    if (type && other_type)
      // Clang lets a typedef and a class have one name.
      conflicts = !isSame(type, other_type) && (named->kind == DeclKind::Typedef) == (other->kind == DeclKind::Typedef);
    else if (type || other_type)
      // A function or variable hides a class.
      conflicts = named->kind == DeclKind::Typedef || other->kind == DeclKind::Typedef;
    else if (!isFunctionLike(named) || !isFunctionLike(other))
      conflicts = named->kind != DeclKind::Namespace || other->kind != DeclKind::Namespace;
    else if ((d->kind == DeclKind::Using ? static_cast<const UsingDecl *>(d)->is_block_external
                                         : d->kind == DeclKind::Function) &&
             !is_class)
      for (Decl *o = target; o && !conflicts; o = o->next)
        if (const Decl *g = targetOf(o); g->kind == DeclKind::Function && g != other && !g->is_hidden) {
          const auto &a = static_cast<const Function &>(*g), &b = static_cast<const Function &>(*other);
          conflicts =
              isSame(a.type, b.type) && !(a.is_extern_c && b.is_extern_c) && !a.requires_token && !b.requires_token;
        }
    if (conflicts)
      return complain(loc, "target of using declaration conflicts with declaration already in scope");
  }
  return true;
}

bool Parser::checkStaticMember(const DeclSpec &spec, const Declarator &d, QualType type) {
  const bool has_init = at(Tok::Equal) || at(Tok::LBrace);
  if (!checkNameOfClass(d.name, d.loc))
    return false;
  if (at(Tok::Colon))
    return failTo(d.loc, "static member " + quoted(d.name) + " cannot be a bit-field");
  if (!has_init && containsAuto(type))
    return failTo(d.loc, "declaration of variable " + quoted(d.name) + " with deduced type '" + print(type) +
                             "' requires an initializer");
  if (static_cast<const Record *>(names->owner)->is_local && d.name && !spec.is_friend)
    if (const auto &r = *static_cast<const Record *>(names->owner); r.name)
      return complain(d.loc, "static data member " + quoted(d.name) + " not allowed in local " +
                                 (r.is_union           ? "union '"
                                  : r.is_class_keyword ? "class '"
                                                       : "struct '") +
                                 std::string(r.name->name) + "'");
  if (spec.is_constexpr) {
    QualType element = type;
    while (element->isArray())
      element = element.element();
    return has_init || element->isRecord() || element->is_dependent ||
           complain(d.loc, "constexpr variable " + quoted(d.name) + " must be initialized by a constant expression");
  }
  if (!has_init || spec.is_inline || type->is_dependent || containsAuto(type))
    return true;
  if (!type.isConst())
    return complain(d.loc, "non-const static data member must be initialized out of line");
  if (type.isVolatile())
    return complain(d.loc, "static const volatile data member must be initialized out of line");
  if (type->isInteger())
    return true;
  return complain(d.loc, "in-class initializer for static data member of type '" + print(type) +
                             "' requires 'constexpr' specifier");
}
} // namespace lamvil
