//===- Declarations.cpp - Specifiers, declarators, records, functions -----===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Specifiers
//===----------------------------------------------------------------------===//

unsigned Parser::parseQualifiers(Attributes &attrs) {
  unsigned quals = 0;
  for (;;) {
    if (at(Tok::Const))
      quals |= QualType::Const;
    else if (at(Tok::Volatile))
      quals |= QualType::Volatile;
    else if (at(Tok::Restrict))
      quals |= QualType::Restrict;
    else if (at(Tok::Attribute)) {
      parseGNUAttribute(attrs);
      continue;
    } else if (!at(Tok::Extension) && !at(Tok::Nullability))
      return quals;
    next();
  }
}

// Whether 'restrict' may stand on the type.
bool Parser::checkRestrict(QualType type, SourceLoc loc) {
  QualType t = type;
  while (t->isArray())
    t = t->element;
  if (t->is_dependent || t->isReference() || t->isMemberPointer())
    return true;
  if (!t->isPointer())
    return complain(loc, "restrict requires a pointer or reference ('" + print(type) + "' is invalid)");
  return !t->element->isFunction() ||
         complain(loc, "pointer to function type '" + print(t->element) + "' may not be 'restrict' qualified");
}

void Parser::parseSpecifiers(DeclSpec &spec, bool is_type_only) {
  spec.loc = t->loc;
  spec.is_type_only = is_type_only;
  unsigned quals = 0, num_long = 0;
  bool is_signed = false, is_unsigned = false, is_short = false, is_complex = false, is_atomic = false;
  // The type without signed, long and the like.
  QualType type;
  Tok base = Tok::Eof;
  SourceLoc type_end = 0;
  auto fail_two_types = [&] {
    // It can also be the second of the two that defines a type.
    const char *const keyword = !type_end                ? nullptr
                                : type->isEnum()         ? "enum"
                                : type->record->is_union ? "union"
                                                         : "struct";
    fail(keyword             ? type_end
         : spec.defines_type ? spec.loc
                             : t->loc,
         keyword ? std::string("expected ';' after ") + keyword : "cannot combine with previous type specifier");
  };
  auto set_type = [&](QualType q) {
    if (type || base != Tok::Eof)
      fail_two_types();
    type = q;
    if (spec.defines_type)
      type_end = t[-1].loc + 1;
  };
  auto set_storage = [&](Storage s) {
    static const char *const words[] = {"", "extern", "static", "auto", "register", "typedef"};
    if (is_type_only)
      fail(t->loc, "type name does not allow a storage class");
    if (spec.storage == s && s != Storage::None && !failed())
      return;
    if (spec.storage != Storage::None || spec.is_mutable)
      fail(t->loc, std::string("cannot combine with previous '") +
                       (spec.is_mutable ? "mutable" : words[unsigned(spec.storage)]) + "' declaration specifier");
    spec.storage = s;
  };
  for (; !failed(); next()) {
    switch (t->kind) {
    case Tok::Typedef:
      set_storage(Storage::Typedef);
      continue;
    case Tok::Extern:
      set_storage(Storage::Extern);
      if (!failed() && t->ident->name == "__private_extern__")
        spec.attrs.visibility = spec.attrs.own_visibility = 3;
      continue;
    case Tok::Static:
      set_storage(Storage::Static);
      continue;
    case Tok::Register:
      set_storage(Storage::Register);
      continue;
    case Tok::Auto:
      if (is_cxx && options.lang.standard >= LangOptions::CXX11) {
        set_type(is_in_prototype && !hasTrailingResult(t + 1) ? inventedType(nullptr) : types.get(TypeKind::Auto));
        continue;
      }
      if (options.lang.standard == LangOptions::C23 && !type && base == Tok::Eof && !isTypeStart(peek())) {
        spec.is_auto_type = true;
        type = types.intType();
      } else {
        set_storage(Storage::Auto);
      }
      continue;
    case Tok::Thread:
    case Tok::ThreadLocal:
      spec.is_thread = true, spec.may_run_code = is_cxx && at(Tok::ThreadLocal) && textOf(*t) != "_Thread_local";
      spec.thread_keyword = at(Tok::Thread) ? "__thread" : "_Thread_local";
      continue;
    case Tok::Constexpr:
      spec.is_constexpr = true;
      continue;
    case Tok::Consteval:
      spec.is_consteval = true;
      continue;
    case Tok::Constinit:
      spec.is_constinit = true;
      continue;
    case Tok::Virtual:
      spec.is_virtual = true;
      continue;
    case Tok::Friend:
      spec.is_friend = true;
      continue;
    case Tok::Mutable:
      if (spec.storage != Storage::None)
        set_storage(Storage::None);
      spec.is_mutable = true;
      continue;
    case Tok::Explicit:
      spec.is_explicit = true;
      if (peek().is(Tok::LParen)) {
        spec.explicit_token = indexOf(t) + 2;
        t = afterBracket(t + 1) - 1;
      }
      continue;
    case Tok::Inline:
      spec.is_inline = true;
      continue;
    case Tok::Noreturn:
      spec.attrs.is_noreturn = true;
      continue;
    case Tok::Extension:
    case Tok::Nullability:
      continue;
    case Tok::Const:
      quals |= QualType::Const;
      continue;
    case Tok::Volatile:
      quals |= QualType::Volatile;
      continue;
    case Tok::Restrict:
      quals |= QualType::Restrict;
      continue;
    case Tok::Attribute:
      parseGNUAttribute(spec.attrs);
      --t;
      continue;
    case Tok::LBracket:
      if (!peek().is(Tok::LBracket))
        break;
      // Behind the type they belong to it.
      parseBracketAttributes(spec.attrs, type || base != Tok::Eof ? AttributePlaces::OnType : 0);
      --t;
      continue;
    case Tok::Alignas:
      parseAlignas(spec.attrs);
      --t;
      continue;
    case Tok::Atomic:
      if (peek().is(Tok::LParen)) {
        next(), next();
        QualType q = parseTypeName();
        if (!at(Tok::RParen))
          expect(Tok::RParen);
        set_type(types.atomicOf(q));
      } else {
        is_atomic = true;
      }
      continue;
    case Tok::Signed:
      is_signed = true;
      continue;
    case Tok::Unsigned:
      is_unsigned = true;
      continue;
    case Tok::Short:
      is_short = true;
      continue;
    case Tok::Long:
      ++num_long;
      continue;
    case Tok::Complex:
      is_complex = true;
      continue;
    case Tok::Void:
    case Tok::Bool:
    case Tok::BoolCXX:
    case Tok::CharType:
    case Tok::Int:
    case Tok::Float:
    case Tok::Double:
    case Tok::Float16:
    case Tok::BFloat16:
    case Tok::Float128:
    case Tok::Int128:
    case Tok::WChar:
    case Tok::Char8:
    case Tok::Char16:
    case Tok::Char32:
      if (type || base != Tok::Eof)
        fail_two_types();
      base = t->kind;
      continue;
    case Tok::BitInt:
      unsupported(t->loc, "_BitInt");
      continue;
    case Tok::Imaginary:
      unsupported(t->loc, "_Imaginary");
      continue;
    case Tok::Class:
    case Tok::Struct:
    case Tok::Union:
      if (is_cxx) {
        set_type(parseRecordCXX(spec));
      } else {
        const QualType q = parseRecord(at(Tok::Union));
        spec.declares_type = true, spec.defines_type = t[-1].is(Tok::RBrace);
        set_type(q);
      }
      while (at(Tok::PragmaBegin) && !failed())
        parsePragma();
      --t;
      continue;
    case Tok::Enum:
      set_type(is_cxx ? parseEnumCXX(spec) : parseEnum());
      spec.declares_type = true;
      --t;
      continue;
    case Tok::Typename:
      next();
      set_type(parseTypeOfName(true));
      --t;
      continue;
    case Tok::Decltype:
      // decltype(x)::type is a name, and decltype(x)::* a declarator.
      if (type && isMemberPointerAt(t))
        break;
      set_type(afterBracket(t + 1)->is(Tok::ColonColon) ? parseTypeOfName(true) : parseDecltype());
      --t;
      continue;
    case Tok::Typeof:
    case Tok::TypeofUnqual: {
      bool drops_quals = at(Tok::TypeofUnqual);
      QualType q = parseTypeof();
      set_type(drops_quals ? types.unqualified(q) : q);
      --t;
      continue;
    }
    case Tok::AutoType:
      spec.is_auto_type = true;
      set_type(types.intType());
      continue;
    case Tok::ColonColon:
    case Tok::Identifier: {
      if (type || base != Tok::Eof || is_signed || is_unsigned || is_short || num_long || is_complex)
        break;
      if (is_cxx) {
        if (!is_type_only && isConstructorName())
          break;
        type = parseNamedType();
        if (const Token *after; !failed() && !type && conceptAt(t, after)) {
          const Token *const constraint = std::exchange(t, after);
          if (at(Tok::Auto)) {
            type =
                is_in_prototype ? inventedType(constraint) : types.constrainedAuto(TypeKind::Auto, indexOf(constraint));
            continue;
          }
          if (at(Tok::Decltype)) {
            type = parseDecltype();
            if (type->kind == TypeKind::DecltypeAuto)
              type = types.constrainedAuto(TypeKind::DecltypeAuto, indexOf(constraint));
            --t;
            continue;
          }
          t = constraint;
        }
        // C++20: no typename where nothing else can be.
        if (!failed() && !type && (is_type_only || is_in_prototype || !isBlockScope())) {
          const Token *const start = t;
          type = parseImpliedTypename();
          if (type && !is_type_only && isFreeParameter() &&
              !complain(start->loc,
                        "missing 'typename' prior to dependent type name '" + spellingOfName(start, t) + "'"))
            break;
        }
        if (failed() || !type)
          break;
        --t;
        continue;
      }
      if (at(Tok::ColonColon))
        break;
      Decl *d = lookup(t->ident);
      if (!d || d->kind != DeclKind::Typedef)
        break;
      type = d->type;
      continue;
    }
    default:
      break;
    }
    break;
  }
  if (failed()) {
    spec.type = types.intType();
    return;
  }
  const bool has_modifier = is_signed || is_unsigned || is_short || num_long;
  if (type) {
    if (has_modifier || is_complex)
      return fail(spec.loc, "invalid combination of type specifiers");
  } else {
    if (base == Tok::Eof && !has_modifier && !is_complex)
      spec.is_implicit_int = true;
    TypeKind kind = TypeKind::Int;
    bool is_valid = !(is_signed && is_unsigned) && num_long <= 2 && !(is_short && num_long);
    switch (base) {
    case Tok::Eof:
      if (is_complex && !has_modifier) {
        kind = TypeKind::Double;
        break;
      }
      [[fallthrough]];
    case Tok::Int:
      kind = is_short        ? TypeKind::Short
             : num_long == 1 ? TypeKind::Long
             : num_long == 2 ? TypeKind::LongLong
                             : TypeKind::Int;
      kind = TypeKind(unsigned(kind) + is_unsigned);
      break;
    case Tok::CharType:
      is_valid &= !is_short && !num_long;
      kind = is_signed ? TypeKind::SChar : is_unsigned ? TypeKind::UChar : TypeKind::Char;
      if (options.unsigned_char && kind == TypeKind::Char)
        kind = TypeKind::UChar;
      break;
    case Tok::Int128:
      is_valid &= !is_short && !num_long;
      kind = is_unsigned ? TypeKind::UInt128 : TypeKind::Int128;
      break;
    case Tok::Double:
      is_valid &= !is_signed && !is_unsigned && !is_short && num_long <= 1;
      kind = num_long ? TypeKind::LongDouble : TypeKind::Double;
      break;
    default:
      is_valid &= !has_modifier;
      kind = base == Tok::Void       ? TypeKind::Void
             : base == Tok::Float    ? TypeKind::Float
             : base == Tok::Float16  ? TypeKind::Float16
             : base == Tok::BFloat16 ? TypeKind::BFloat16
             : base == Tok::Float128 ? TypeKind::Float128
             : base == Tok::WChar    ? TypeKind::WChar
             : base == Tok::Char8    ? TypeKind::Char8
             : base == Tok::Char16   ? TypeKind::Char16
             : base == Tok::Char32   ? TypeKind::Char32
                                     : TypeKind::Bool;
      is_valid &= !is_complex || base != Tok::Void;
      break;
    }
    if (!is_valid)
      return fail(spec.loc, "invalid combination of type specifiers"), void(spec.type = types.intType());
    type = types.get(kind);
    if (is_complex)
      type = types.complexOf(type);
  }
  type = applyTypeAttributes(type, spec.attrs, spec.loc);
  if (is_atomic)
    type = types.atomicOf(type);
  // Of a function type that a template argument gives, qualifiers are dropped.
  if ((quals & QualType::Restrict) && !failed() && !(is_cxx && type->isFunction()) && !checkRestrict(type, spec.loc))
    return;
  spec.type = type->isReference() || type->isFunction() ? type : types.qualified(type, quals);
}

QualType Parser::parseTypeof() {
  if (!peek().is(Tok::LParen)) {
    next();
    const UnevaluatedGuard guard(*this);
    const NodeId e = parseUnary();
    return typeOf(is_cxx ? resolveName(e) : e);
  }
  if (const Token *const start = t, *const after = afterBracket(t + 1);
      is_cxx && isDependent(start, after) && !failed()) {
    t = after;
    return types.dependentTokens(encodedText(start, after));
  }
  next();
  const BracketGuard bracket_guard(*this);
  const bool is_type = is_cxx ? isCastAt() : isTypeName(peek());
  expect(Tok::LParen);
  QualType type;
  if (is_type) {
    type = parseTypeName();
  } else {
    // The operand is not evaluated.
    const UnevaluatedGuard guard(*this);
    size_t first = pending_sizes.size();
    NodeId e = parseExpression();
    type = typeOf(is_cxx ? resolveName(e) : e);
    pending_sizes.resize(first);
  }
  expect(Tok::RParen);
  return type;
}

//===----------------------------------------------------------------------===//
// Records and enumerations
//===----------------------------------------------------------------------===//

QualType Parser::parseRecord(bool is_union) {
  const SourceLoc loc = t->loc;
  next();
  Attributes attrs;
  parseAttributes(attrs, AttributePlaces::OnClass);
  Identifier *name = nullptr;
  if (at(Tok::Identifier)) {
    name = t->ident;
    next();
  }
  const bool is_definition = at(Tok::LBrace);
  if (!name && !is_definition) {
    fail(loc, "expected the name of a structure or its fields");
    return types.intType();
  }
  Record *r = nullptr;
  if (name) {
    // "struct S;" and a definition declare it in this scope.
    auto *d = static_cast<Decl *>(name->tag);
    if (d && (is_definition || at(Tok::Semi)) && !lookupInScope(name, /*is_tag=*/true))
      d = nullptr;
    if (d) {
      if (d->kind != DeclKind::Record || static_cast<Record *>(d)->is_union != is_union) {
        fail(loc, "use of '" + std::string(name->name) + "' with a tag of another kind");
        return types.intType();
      }
      r = static_cast<Record *>(d);
    }
  }
  if (!r) {
    r = create<Record>(DeclKind::Record, loc, name, {});
    r->is_union = is_union;
    r->type = types.record(r);
    if (name)
      bind(r, /*is_tag=*/true);
  }
  if (!is_definition)
    return r->type;
  if (r->is_complete || r->is_being_defined) {
    fail(loc, "redefinition of '" + print(r->type) + "'");
    return r->type;
  }
  r->is_being_defined = true;
  next();
  std::vector<Field *> fields;
  parseFields(*r, fields);
  expect(Tok::RBrace);
  parseAttributes(attrs, AttributePlaces::OnClass);
  if (failed())
    return r->type;
  for (size_t i = 0; i != fields.size(); ++i)
    fields[i]->index = i;
  r->fields = arena.copy(std::span<Field *const>(fields.data(), fields.size()));
  if (!layOut(*r, attrs.align, attrs.packed, pack, false, options.target))
    fail(loc, "'" + print(r->type) + "' is too large");
  else
    checkAlignas(attrs, attrs, r->type, r->align);
  r->is_transparent_union = attrs.transparent_union && is_union;
  r->may_alias = attrs.may_alias;
  r->is_being_defined = false;
  r->is_complete = true;
  return r->type;
}

void Parser::failWithoutType(const Declarator &d) {
  // "Foo x;" was read as a declaration of Foo.
  if (d.name && (at(Tok::Identifier) || at(Tok::Star) || at(Tok::Amp)))
    return fail(d.loc, "unknown type name '" + std::string(d.name->name) + "'");
  fail(d.loc, "a type specifier is required for all declarations");
}

void Parser::parseFields(Record &r, std::vector<Field *> &fields) {
  auto add_field = [&](DeclSpec &spec, Declarator &d) {
    QualType type = applyTypeAttributes(d.type, d.attrs, d.loc);
    Field *f = create<Field>(DeclKind::Field, d.loc, d.name, type);
    const uint32_t place = at(Tok::Colon) ? AttributePlaces::OnBitField : AttributePlaces::OnField;
    if (!checkPlace(spec.attrs, place) || !checkPlace(d.attrs, place))
      return;
    f->align = std::max(spec.attrs.align, d.attrs.align);
    if (!checkAlignas(spec.attrs, d.attrs, type))
      return;
    f->is_packed = spec.attrs.packed || d.attrs.packed;
    if (accept(Tok::Colon)) {
      __int128 width = 0;
      parseConstant(width, "the width of a bit-field");
      parseAttributes(d.attrs);
      f->align = std::max(f->align, d.attrs.align);
      f->is_packed |= d.attrs.packed;
      if (failed())
        return;
      f->is_bit_field = true;
      if (!type->isInteger() || width < 0 || width > widthOf(type) || (!width && d.name))
        return fail(d.loc, "invalid bit-field");
      f->bit_width = width;
    } else if (type->isArray() && type->is_unbounded) {
      if (!at(Tok::Semi) || !peek().is(Tok::RBrace)) {
        // GNU allows it in a union and before the end.
        if (!requireComplete(type.element(), d.loc))
          return;
      }
      r.has_flexible_array = true;
    } else if (type->isFunction() || (!isComplete(type) && !failed())) {
      return fail(d.loc, "field has incomplete type '" + print(type) + "'");
    } else if (isVariable(type)) {
      return unsupported(d.loc, "variable array in a structure");
    }
    r.has_const_field |= type.isConst() || (type->isRecord() && type->record->has_const_field);
    if (d.name)
      for (const Field *g : fields)
        if (g->name == d.name)
          return fail(d.loc, "duplicate member '" + std::string(d.name->name) + "'");
    fields.push_back(f);
  };
  while (!failed() && !at(Tok::RBrace) && !at(Tok::Eof)) {
    if (accept(Tok::Semi) || parseStaticAssert())
      continue;
    if (at(Tok::PragmaBegin)) {
      parsePragma();
      continue;
    }
    DeclSpec spec;
    parseSpecifiers(spec);
    if (failed())
      return;
    if (spec.is_implicit_int || spec.storage != Storage::None)
      return fail(spec.loc, "expected the type of a field");
    if (at(Tok::Semi)) {
      // Only a record without a tag has its fields here.
      if (spec.type->isRecord() && !spec.type->record->name) {
        Declarator d;
        d.loc = spec.loc, d.type = spec.type;
        add_field(spec, d);
        if (!failed())
          fields.back()->is_anonymous = true;
      }
      next();
      continue;
    }
    do {
      Declarator d;
      d.loc = t->loc;
      const bool outer = std::exchange(folds_bounds, true);
      if (at(Tok::Colon))
        d.type = spec.type;
      else
        parseDeclarator(spec.type, d);
      folds_bounds = outer;
      if (failed())
        return;
      add_field(spec, d);
    } while (!failed() && accept(Tok::Comma));
    expect(Tok::Semi);
  }
}

QualType Parser::parseEnum() {
  const SourceLoc loc = t->loc;
  next();
  Attributes attrs;
  parseAttributes(attrs, AttributePlaces::OnEnum);
  Identifier *name = nullptr;
  if (at(Tok::Identifier)) {
    name = t->ident;
    next();
  }
  QualType fixed;
  if (at(Tok::Colon) && (isTypeName(peek()))) {
    next();
    DeclSpec spec;
    parseSpecifiers(spec, /*is_type_only=*/true);
    fixed = QualType(spec.type->canonical);
    if (!failed() && !fixed->isBuiltinInteger())
      fail(loc, "the underlying type of an enumeration is no integer");
  }
  const bool is_definition = at(Tok::LBrace);
  if (!name && !is_definition) {
    fail(loc, "expected the name of an enumeration or its constants");
    return types.intType();
  }
  Enum *e = nullptr;
  if (name) {
    auto *d = static_cast<Decl *>(name->tag);
    if (d && (is_definition || at(Tok::Semi)) && !lookupInScope(name, /*is_tag=*/true))
      d = nullptr;
    if (d && d->kind != DeclKind::Enum) {
      fail(loc, "use of '" + std::string(name->name) + "' with a tag of another kind");
      return types.intType();
    }
    e = static_cast<Enum *>(d);
  }
  if (!e) {
    e = create<Enum>(DeclKind::Enum, loc, name, {});
    e->type = types.enumeration(e);
    // GNU: until it is defined it is like unsigned int, but not complete.
    e->underlying = fixed ? fixed : types.get(TypeKind::UInt);
    e->is_complete = e->is_fixed = bool(fixed);
    if (name)
      bind(e, /*is_tag=*/true);
  }
  if (!is_definition)
    return e->type;
  if (e->is_complete && !e->is_fixed) {
    fail(loc, "redefinition of '" + print(e->type) + "'");
    return e->type;
  }
  next();
  __int128 value = -1, min = 0, max = 0;
  std::vector<EnumConstant *> constants;
  QualType type = fixed ? e->type : types.intType();
  while (!failed() && !at(Tok::RBrace)) {
    if (!at(Tok::Identifier)) {
      fail(t->loc, "expected the name of an enumeration constant");
      break;
    }
    Identifier *id = t->ident;
    SourceLoc constant_loc = t->loc;
    next();
    Attributes ignored;
    parseAttributes(ignored, AttributePlaces::OnEnumerator);
    ++value;
    if (accept(Tok::Equal)) {
      NodeId n = rvalue(parseBinary(1));
      if (at(Tok::Question)) {
        SourceLoc question = t->loc;
        next();
        NodeId a = parseExpression();
        expect(Tok::Colon);
        n = conditional(n, a, parseAssignment(), question);
      }
      ConstantValue v;
      if (failed())
        break;
      if (!typeOf(n)->isInteger() || !foldInteger(n, v)) {
        fail(constant_loc, "the value of '" + std::string(id->name) + "' is not an integer constant expression");
        break;
      }
      value = v.bits;
      // Until the end the constant has the type of the expression, or int if that holds it.
      if (!fixed)
        type = value >= INT32_MIN && value <= INT32_MAX ? types.intType() : typeOf(n);
    } else if (!fixed && value > INT32_MAX) {
      type = types.get(value <= UINT32_MAX && type->kind != TypeKind::Int ? TypeKind::UInt
                       : value > INT64_MAX                                ? TypeKind::ULong
                                                                          : TypeKind::Long);
    }
    if (lookupInScope(id)) {
      fail(constant_loc, "redefinition of '" + std::string(id->name) + "'");
      break;
    }
    min = std::min(min, value), max = std::max(max, value);
    EnumConstant *c = create<EnumConstant>(DeclKind::EnumConstant, constant_loc, id, type);
    c->value = value;
    bind(c);
    constants.push_back(c);
    if (!accept(Tok::Comma))
      break;
  }
  expect(Tok::RBrace);
  parseAttributes(attrs, AttributePlaces::OnEnum);
  if (failed())
    return e->type;
  if (!fixed) {
    TypeKind kind = min < 0 ? (min >= INT32_MIN && max <= INT32_MAX ? TypeKind::Int : TypeKind::Long)
                            : (max <= UINT32_MAX ? TypeKind::UInt : TypeKind::ULong);
    if (attrs.packed)
      kind = min < 0 ? (min >= -128 && max <= 127       ? TypeKind::SChar
                        : min >= -32768 && max <= 32767 ? TypeKind::Short
                                                        : kind)
                     : (max <= 255     ? TypeKind::UChar
                        : max <= 65535 ? TypeKind::UShort
                                       : kind);
    e->underlying = types.get(kind);
    if (!attrs.mode.empty())
      e->underlying = applyTypeAttributes(e->underlying, attrs, loc);
    // Constants that do not all fit in int have the type of the enumeration.
    if (min < INT32_MIN || max > INT32_MAX)
      for (EnumConstant *c : constants)
        c->type = options.lang.standard == LangOptions::C23 ? e->type : types.get(kind);
  }
  e->is_complete = true;
  e->constants = arena.copy(std::span<const EnumConstant *const>(constants.data(), constants.size()));
  return e->type;
}

//===----------------------------------------------------------------------===//
// Declarators
//===----------------------------------------------------------------------===//

QualType Parser::parseTypeName(const char *place) {
  DeclSpec spec;
  spec.place = place;
  parseSpecifiers(spec, /*is_type_only=*/true);
  if (spec.is_implicit_int)
    fail(spec.loc, "expected a type");
  Declarator d;
  d.loc = t->loc;
  parseDeclarator(spec.type, d, /*is_abstract_allowed=*/true);
  // "auto f() -> T override": the type ends in front of it.
  if (is_cxx && d.name && t[-1].is(Tok::Identifier) && (d.name->name == "override" || d.name->name == "final"))
    --t;
  else if (d.name)
    fail(d.loc, "a type name declares nothing");
  if (is_cxx && !failed())
    checkNoDefaultArguments(d.params);
  // It belongs to the list that the type is in.
  if (d.is_pack && !failed() && t[-1].is(Tok::Ellipsis))
    --t;
  return failed() ? types.intType() : d.type;
}

void Parser::parseDeclarator(QualType base, Declarator &d, bool is_abstract_allowed) {
  QualType type = parsePointers(base, d);
  d.type = parseDirectDeclarator(type, d, is_abstract_allowed);
  if (!d.name && !is_abstract_allowed)
    fail(d.loc, "expected a name in the declaration");
  if (failed())
    return void(d.type = types.intType());
  // Attributes and the name for the assembler.
  if (!d.name && !atAttribute())
    return;
  while (!failed()) {
    if (at(Tok::Asm)) {
      next();
      asm_loc = t[-1].loc;
      std::string_view label = attributeString();
      // Elsewhere symbols are named without the underscore that they have in Mach-O.
      if (options.target.isMacOS())
        label = label.starts_with('_') ? label.substr(1) : arena.save("\1" + std::string(label));
      d.attrs.asm_name = label;
    } else if (atAttribute()) {
      parseAttributes(d.attrs);
    } else {
      break;
    }
  }
}

QualType Parser::parsePointers(QualType base, Declarator &d) {
  parseAttributes(d.attrs);
  bool is_written_reference = false;
  for (;;) {
    if (is_cxx) {
      if ((at(Tok::Amp) || at(Tok::AmpAmp) || at(Tok::Star)) && isDeducedClass(base)) {
        fail(t->loc, std::string("cannot form ") + (at(Tok::Star) ? "pointer" : "reference") +
                         " to deduced class template specialization type");
        return base;
      }
      if (at(Tok::Amp) || at(Tok::AmpAmp)) {
        // Only types that have a name collapse.
        if (std::exchange(is_written_reference, true) &&
            !complain(t->loc, (peek().is(Tok::Identifier) ? "'" + std::string(peek().ident->name) + "'" : "type name") +
                                  " declared as a reference to a reference"))
          return base;
        if (base->isVoid()) {
          fail(t->loc, "cannot form a reference to 'void'");
          return base;
        }
        if (base->isFunction() && (base->method_quals || base->ref_qualifier)) {
          fail(t->loc, "cannot form a reference to the function type '" + print(base) + "'");
          return base;
        }
        base = types.referenceTo(base, at(Tok::AmpAmp));
        next();
        parseAttributes(d.attrs);
        if (accept(Tok::Restrict))
          continue;
        continue;
      }
      if (accept(Tok::Ellipsis)) {
        d.is_pack = true;
        return base;
      }
      if ((at(Tok::Identifier) || at(Tok::ColonColon) || at(Tok::Decltype)) && isMemberPointerAt(t)) {
        base = parseMemberPointer(base);
        if (failed())
          return base;
        Attributes ignored;
        base = base.with(parseQualifiers(ignored));
        continue;
      }
    }
    if (!accept(Tok::Star))
      break;
    if (base->isReference()) {
      fail(t->loc, "'" + print(base) + "' declared as a pointer to a reference");
      return base;
    }
    if (is_cxx && base->isFunction() && (base->method_quals || base->ref_qualifier)) {
      fail(t->loc, "cannot form a pointer to the function type '" + print(base) + "'");
      return base;
    }
    base = types.pointerTo(base);
    // Those of functions and variables are meant for what is declared.
    Attributes &attrs = d.attrs;
    const uint32_t outer_align = std::exchange(attrs.align, 0);
    const bool outer_alias = std::exchange(attrs.may_alias, false);
    for (;;) {
      const SourceLoc loc = t->loc;
      const unsigned quals = parseQualifiers(attrs);
      if ((quals & QualType::Restrict) && !checkRestrict(base, loc))
        return base;
      base = base.with(quals);
      if (at(Tok::Atomic)) {
        next();
        base = types.atomicOf(base);
        continue;
      }
      if (!at(Tok::LBracket) || !peek().is(Tok::LBracket))
        break;
      parseBracketAttributes(attrs, AttributePlaces::OnChunk);
    }
    if (attrs.align || attrs.may_alias)
      base = types.attributed(base, attrs.align, attrs.may_alias);
    attrs.align = outer_align, attrs.may_alias = outer_alias;
  }
  return base;
}

QualType Parser::parseDirectDeclarator(QualType base, Declarator &d, bool is_abstract_allowed) {
  if (failed())
    return base;
  if (at(Tok::LParen)) {
    // A declarator in parentheses, or parameters without a name before them.
    const Token &after = peek();
    const bool is_expansion = is_cxx && after.is(Tok::Identifier) && is_abstract_allowed && ellipsisAfter(&after);
    bool is_nested = after.is(Tok::Star) || (after.is(Tok::LParen) && !(is_cxx && is_abstract_allowed)) ||
                     (is_cxx && isNestedDeclarator(after, is_abstract_allowed)) ||
                     (after.is(Tok::Attribute) && !isDeclarationStart(*afterBracket(&after + 1))) ||
                     (after.is(Tok::LBracket) && !is_cxx) ||
                     (after.is(Tok::Identifier) && !is_expansion && !isTypeName(after)) ||
                     // Redeclares the name of a type.
                     (after.is(Tok::Identifier) && !is_abstract_allowed);
    if (is_nested) {
      // The suffixes behind the parentheses belong to the type inside.
      const Token *open = t;
      t = afterBracket(open);
      Declarator outer;
      // "T(*p)(&x)" has an initializer.
      if (!is_cxx || is_abstract_allowed || !at(Tok::LParen) || isParameterClause(t))
        base = parseSuffixes(base, outer, /*is_direct=*/true);
      const Token *end = t;
      t = open + 1;
      QualType inner = parsePointers(base, d);
      QualType type = parseDirectDeclarator(inner, d, is_abstract_allowed);
      if (type == base && !d.has_params && outer.has_params) {
        // int (f)(int a)
        d.has_params = true;
        d.params = std::move(outer.params);
        d.old_style_names = std::move(outer.old_style_names);
        d.noexcept_token = outer.noexcept_token, d.requires_token = outer.requires_token;
        d.may_throw = outer.may_throw;
      } else if (is_cxx && !failed()) {
        checkNoDefaultArguments(outer.params);
      }
      if (!failed() && t != &tokens[open->match]) {
        fail(t->loc, "expected ')'");
        return type;
      }
      if (!failed())
        t = end;
      return type;
    }
  }
  if (is_cxx && (at(Tok::Identifier) || at(Tok::ColonColon) || at(Tok::Operator) || at(Tok::Tilde))) {
    base = parseDeclaratorName(base, d);
    if (at(Tok::LParen) && !failed()) {
      const Decl *known = d.id && d.id->scope && d.name ? findIn(*d.id->scope, d.name) : nullptr;
      if (d.id ? known && isVariableName(*known) : !isParameterClause(t))
        return base;
    }
  } else if (at(Tok::Identifier)) {
    d.name = t->ident;
    d.loc = t->loc;
    next();
    if (at(Tok::LBracket) && peek().is(Tok::LBracket))
      parseBracketAttributes(d.attrs);
  } else if (is_cxx && num_packs && at(Tok::LParen) && !isParameterClause(t)) {
    // "T(x...)" is a value.
    fail(t->loc, "expected the type of a parameter");
    return base;
  }
  return parseSuffixes(base, d, /*is_direct=*/true);
}

QualType Parser::parseSuffixes(QualType base, Declarator &d, bool is_direct) {
  if (failed())
    return base;
  if (at(Tok::LBracket) && !peek().is(Tok::LBracket))
    return parseArraySuffix(base, d);
  if (at(Tok::LParen))
    return parseParameters(base, d, is_direct);
  return base;
}

QualType Parser::parseArraySuffix(QualType base, Declarator &d) {
  const SourceLoc loc = t->loc;
  const Token *close = &tokens[t->match];
  next();
  Attributes ignored;
  d.array_quals |= parseQualifiers(ignored);
  accept(Tok::Static);
  d.array_quals |= parseQualifiers(ignored);
  NodeId size = NodeId::None;
  bool is_unknown = at(Tok::Star) && &peek() == close;
  TemplateArg dependent_size;
  if (is_unknown)
    next();
  else if (is_cxx && isDependent(t, close))
    dependent_size = dependentValue(std::exchange(t, close), close);
  else if (!at(Tok::RBracket))
    size = is_cxx ? arrayBound(parseAssignment(), d.name) : rvalue(parseAssignment());
  expect(Tok::RBracket);
  // "char s[]("abc")" has an initializer.
  QualType element = is_cxx && at(Tok::LParen) ? base : parseSuffixes(base, d, /*is_direct=*/false);
  if (failed())
    return element;
  // C++ needs a complete class only where there is an object.
  if (element->isFunction() || element->isVoid() ||
      (!element->is_dependent && !(is_cxx && element->isRecord()) && !tryComplete(element) && !isVariable(element))) {
    fail(loc, "array has incomplete element type '" + print(element) + "'");
    return element;
  }
  QualType type;
  if (dependent_size.kind != TemplateArg::None) {
    type = types.dependentArrayOf(element, dependent_size);
  } else if (is_unknown) {
    type = types.variableArrayOf(element, nullptr);
  } else if (size == NodeId::None) {
    type = types.unboundedArrayOf(element);
  } else {
    if (!typeOf(size)->isInteger()) {
      fail(loc, "size of array has non-integer type '" + print(typeOf(size)) + "'");
      return element;
    }
    ConstantValue v;
    bool is_constant = isIntConst(size);
    if (is_constant)
      v.bits = node(size).int_value;
    else if (is_cxx && !function && !is_in_prototype) {
      fail(loc, "the size of an array is not an integer constant expression");
      return element;
    } else if (!is_cxx && !is_in_prototype && (!function || folds_bounds || at(Tok::Equal)))
      is_constant = foldInteger(size, v);
    if (is_constant) {
      __int128 count = v.bits;
      const bool has_size = !element->is_dependent && !isVariable(element) && isComplete(element);
      if (count < 0 || count > INT64_MAX / std::max<__int128>(1, has_size ? sizeOf(element) : 1)) {
        fail(loc, count < 0 ? "array declared as an array with a negative size" : "the array is too large");
        return element;
      }
      type = types.arrayOf(element, count);
    } else if (!function && !is_in_prototype) {
      fail(loc, "variable length array declaration not allowed at file scope");
      return element;
    } else {
      Variable *count = createLocal(types.sizeType(), nullptr, loc);
      pending_sizes.push_back(declareNode(count, cast(size, types.sizeType()), loc));
      type = types.variableArrayOf(element, count);
    }
  }
  return checkElement(element, loc) ? type : element;
}

QualType Parser::adjustParameter(QualType type, unsigned array_quals) {
  if (type->isArray())
    return types.pointerTo(types.qualified(type.element(), type.quals())).with(array_quals);
  if (type->isFunction())
    return types.pointerTo(type);
  return type;
}

QualType Parser::parseParameters(QualType result, Declarator &d, bool is_direct) {
  if (is_cxx)
    return parseParametersCXX(result, d, is_direct);
  const SourceLoc loc = t->loc;
  const Token *close = &tokens[t->match];
  next();
  std::vector<Variable *> params;
  std::vector<QualType> param_types;
  std::vector<Identifier *> names;
  bool has_prototype = true, is_variadic = false;
  if (at(Tok::RParen)) {
    has_prototype = options.lang.standard == LangOptions::C23;
  } else if (at(Tok::Void) && &peek() == close) {
    next();
  } else if (at(Tok::Identifier) && !isTypeName(*t) && (peek().is(Tok::Comma) || peek().is(Tok::RParen))) {
    has_prototype = false;
    do {
      if (!at(Tok::Identifier)) {
        fail(t->loc, "expected the name of a parameter");
        break;
      }
      names.push_back(t->ident);
      next();
    } while (accept(Tok::Comma));
  } else {
    const bool was_in_prototype = std::exchange(is_in_prototype, true);
    ScopeGuard guard(*this);
    do {
      if (accept(Tok::Ellipsis)) {
        is_variadic = true;
        break;
      }
      DeclSpec spec;
      parseSpecifiers(spec);
      if (failed())
        break;
      if (spec.is_implicit_int && !options.implicit_int) {
        fail(spec.loc, "expected the type of a parameter");
        break;
      }
      if (spec.is_constexpr && !complain(spec.loc, "function parameter cannot be constexpr"))
        break;
      Declarator p;
      p.loc = t->loc;
      parseDeclarator(spec.type, p, /*is_abstract_allowed=*/true);
      if (failed())
        break;
      QualType type = adjustParameter(applyTypeAttributes(p.type, p.attrs, p.loc), p.array_quals);
      if (type->isVoid()) {
        fail(p.loc, "argument may not have 'void' type");
        break;
      }
      if (spec.is_inline && !complain(spec.loc, "'inline' can only appear on functions"))
        break;
      Variable *v = create<Variable>(DeclKind::Variable, p.loc, p.name, type);
      v->is_local = v->is_parameter = true;
      v->storage = spec.storage;
      if (!checkAttributesOf(*v, spec.attrs) || !checkAttributesOf(*v, p.attrs))
        break;
      v->attrs.assign(p.attrs, arena);
      v->attrs.align = std::max(p.attrs.align, spec.attrs.align);
      if (p.name) {
        if (lookupInScope(p.name))
          fail(p.loc, "redefinition of parameter '" + std::string(p.name->name) + "'");
        bind(v);
      }
      params.push_back(v);
      param_types.push_back(type.unqualified());
    } while (!failed() && accept(Tok::Comma));
    for (uint32_t i = scope_starts[scope_starts.size() - 1]; is_direct && i != bindings.size(); ++i)
      if (auto *x = static_cast<Decl *>(bindings[i].is_tag ? bindings[i].name->tag : bindings[i].name->decl);
          x->kind != DeclKind::Variable)
        d.declared_in_params.push_back({x, bindings[i].is_tag});
    is_in_prototype = was_in_prototype;
  }
  expect(Tok::RParen);
  if (is_direct) {
    d.has_params = true;
    d.params = std::move(params);
    d.old_style_names = std::move(names);
  }
  // f(int)(int) is an error, but f(int)[2] too.
  result = parseSuffixes(result, d, /*is_direct=*/false);
  if (!failed() && (result->isFunction() || result->isArray()))
    fail(loc, std::string("function cannot return ") + (result->isArray() ? "array" : "function") + " type '" +
                  print(result) + "'");
  return types.function(result.unqualified(), param_types, has_prototype, is_variadic);
}

// The declarations between the names of the parameters and the body.
void Parser::parseOldStyleParameters(Declarator &d) {
  std::vector<Variable *> params(d.old_style_names.size());
  while (!failed() && !at(Tok::LBrace)) {
    DeclSpec spec;
    parseSpecifiers(spec);
    if (failed() || at(Tok::Eof))
      return fail(t->loc, "expected the body of a function");
    do {
      Declarator p;
      p.loc = t->loc;
      parseDeclarator(spec.type, p);
      if (failed())
        return;
      size_t i = std::find(d.old_style_names.begin(), d.old_style_names.end(), p.name) - d.old_style_names.begin();
      if (i == params.size() || params[i])
        return fail(p.loc, "'" + std::string(p.name->name) + "' is not a parameter");
      params[i] = create<Variable>(DeclKind::Variable, p.loc, p.name,
                                   adjustParameter(applyTypeAttributes(p.type, p.attrs, p.loc), p.array_quals));
      params[i]->storage = spec.storage;
    } while (accept(Tok::Comma));
    expect(Tok::Semi);
  }
  for (size_t i = 0; i != params.size(); ++i) {
    if (!params[i])
      params[i] = create<Variable>(DeclKind::Variable, d.loc, d.old_style_names[i], types.intType());
    params[i]->is_local = params[i]->is_parameter = true;
  }
  d.params = std::move(params);
}

//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

bool Parser::parseConstant(__int128 &value, const char *what) {
  const SourceLoc loc = t->loc;
  if (is_cxx) {
    NodeId n = contextualInteger(parseConditionalExpression());
    if (!failed() && !constantInteger(n, value))
      fail(loc, std::string(what) + " is not a constant expression");
    return !failed();
  }
  NodeId n = rvalue(parseAssignment());
  if (failed())
    return false;
  ConstantValue v;
  if (!typeOf(n)->isInteger() || !foldInteger(n, v)) {
    fail(loc, std::string(what) + " is not an integer constant expression");
    return false;
  }
  value = v.bits;
  return true;
}

bool Parser::parseStaticAssert() {
  const Token *start = t;
  while (start->is(Tok::Extension))
    ++start;
  if (!start->is(Tok::StaticAssert))
    return false;
  t = start;
  const SourceLoc loc = t->loc;
  next();
  expect(Tok::LParen);
  __int128 value = 0;
  if (is_cxx) {
    const unsigned outer_temporaries = std::exchange(num_temporaries, 0);
    NodeId n = contextualBool(resolveName(parseConditionalExpression()));
    num_temporaries = outer_temporaries;
    if (!failed() && !constantInteger(n, value))
      fail(loc, "static assertion expression is not an integral constant expression" + evaluationNote());
  } else {
    parseConstant(value, "the condition of a static assertion");
  }
  std::string_view message;
  if (accept(Tok::Comma))
    message = parseStringText();
  expect(Tok::RParen);
  expect(Tok::Semi);
  if (!failed() && !value)
    fail(loc, "static assertion failed" + (message.empty() ? "" : ": " + std::string(message)));
  return true;
}

void Parser::mergeAttributes(Entity &e, const Attributes &a) {
  const std::string_view old = e.attrs.rare->asm_name;
  if ((a.noted || a.exclusive || a.own_visibility) && !checkAttributesOf(e, a))
    return;
  if (!a.asm_name.empty() && e.loc && a.asm_name != old && (e.is_used || !old.empty()) &&
      !complain(asm_loc, !old.empty()
                             ? "conflicting asm label"
                             : std::string("cannot apply asm label to ") +
                                   (e.kind == DeclKind::Variable ? "variable" : "function") + " after its first use"))
    return;
  e.attrs.merge(a, arena);
}

void Parser::checkRedeclaration(Entity &previous, QualType type, SourceLoc loc) {
  QualType composite = types.composite(previous.type, type);
  if (!composite) {
    // A builtin function may be declared in another way as long as it is not used before.
    fail(loc, "conflicting types for '" + std::string(previous.name->name) + "': '" + print(type) + "' and '" +
                  print(previous.type) + "'");
    return;
  }
  previous.type = composite;
}

// What is not an object has no alignment.
constexpr char not_aligned[] = "only applies to variables, data members and tag types";

void Parser::declareTypedef(DeclSpec &spec, Declarator &d) {
  if (spec.is_inline && !is_cxx && !complain(spec.loc, "'inline' can only appear on functions"))
    return;
  if (!rejectAlignas(spec.attrs, not_aligned) || !rejectAlignas(d.attrs, not_aligned) ||
      !checkPlace(spec.attrs, AttributePlaces::OnTypedef) || !checkPlace(d.attrs, AttributePlaces::OnTypedef))
    return;
  QualType type = applyTypeAttributes(d.type, d.attrs, d.loc);
  uint32_t align = std::max(spec.attrs.align, d.attrs.align);
  if (align || spec.attrs.may_alias || d.attrs.may_alias)
    type = types.attributed(type, align, spec.attrs.may_alias || d.attrs.may_alias);
  if ((spec.attrs.transparent_union || d.attrs.transparent_union) && type->isRecord() && type->record->is_union)
    type->record->is_transparent_union = true;
  if (spec.is_constexpr && !complain(spec.loc, "typedef cannot be constexpr"))
    return;
  if (is_cxx)
    return declareTypedefCXX(spec, d, type);
  if (Decl *previous = lookupInScope(d.name)) {
    if (previous->kind != DeclKind::Typedef || !types.composite(previous->type, type))
      return fail(d.loc, "redefinition of '" + std::string(d.name->name) + "'");
    return;
  }
  bind(create<Decl>(DeclKind::Typedef, d.loc, d.name, type));
  if (isVariable(type))
    protect();
}

Variable *Parser::createLocal(QualType type, Identifier *name, SourceLoc loc) {
  Variable *v = create<Variable>(DeclKind::Variable, loc, name, type);
  v->is_local = true;
  v->local_scope = scope;
  v->first_node = body ? body->nodes.size() : 0;
  return v;
}

NodeId Parser::declareNode(Variable *v, NodeId init, SourceLoc loc) {
  NodeId n = add(NodeKind::Declare, types.voidType(), loc, init);
  node(n).decl = v;
  if (isVariable(v->type)) {
    NodeId size = sizeOfNode(v->type, loc);
    node(n).b = size;
  }
  QualType element = v->type;
  while (element->isArray())
    element = element.element();
  if (isVariable(v->type) ||
      (is_cxx && (init != NodeId::None || (element->isRecord() && !element->record->has_trivial_destructor))))
    protect();
  return n;
}

void Parser::flushSizes(std::vector<NodeId> &out) {
  out.insert(out.end(), pending_sizes.begin(), pending_sizes.end());
  pending_sizes.clear();
}

// Finds or creates the variable; `d` is a declaration at file scope, extern, or static.
// The register of a variable only matters to asm statements, so it cannot be one that has a use of its own.
bool Parser::checkRegisterVariable(const DeclSpec &spec, const Declarator &d) {
  const std::string_view name = d.attrs.asm_name;
  if (spec.storage != Storage::Register || (!name.ends_with("sp") && !name.ends_with("bp")))
    return true;
  unsupported(d.loc, "variable in a register");
  return false;
}

Variable *Parser::declareVariable(DeclSpec &spec, Declarator &d) {
  const bool is_file = !depth();
  QualType type = applyTypeAttributes(d.type, d.attrs, d.loc);
  if (spec.is_constexpr)
    type = types.qualified(type, QualType::Const);
  // GNU: a name for an address.
  if (type->isVoid() && spec.storage != Storage::Extern) {
    fail(d.loc, "variable has incomplete type 'void'");
    return nullptr;
  }
  if (spec.is_inline && !complain(spec.loc, "'inline' can only appear on functions"))
    return nullptr;
  if (spec.is_thread && !is_file && spec.storage != Storage::Static && spec.storage != Storage::Extern &&
      !complain(d.loc, "'" + std::string(spec.thread_keyword) + "' variables must have global storage"))
    return nullptr;
  if (spec.storage == Storage::None || spec.storage == Storage::Auto || spec.storage == Storage::Register)
    if (!is_file) {
      if (lookupInScope(d.name)) {
        fail(d.loc, "redefinition of '" + std::string(d.name->name) + "'");
        return nullptr;
      }
      if (!checkRegisterVariable(spec, d))
        return nullptr;
      Variable *v = createLocal(type, d.name, d.loc);
      v->storage = spec.storage;
      v->is_constexpr = spec.is_constexpr;
      mergeAttributes(*v, spec.attrs), mergeAttributes(*v, d.attrs);
      return v;
    }
  if (spec.storage == Storage::Register && !d.attrs.asm_name.empty()) {
    unsupported(d.loc, "variable in a register");
    return nullptr;
  }
  if (isVariablyModified(type) && (is_file || spec.storage == Storage::Extern || isVariable(type))) {
    fail(d.loc, "variably modified type of a variable with linkage or static storage");
    return nullptr;
  }
  const TLSKind tls = spec.is_thread ? TLSKind::GeneralDynamic : TLSKind::None;
  Variable *v = nullptr;
  QualType before{};
  const bool has_linkage = is_file || spec.storage == Storage::Extern;
  if (has_linkage) {
    Decl *previous = is_file ? lookupInScope(d.name) : lookup(d.name);
    if (!is_file && previous &&
        (previous->kind != DeclKind::Variable || static_cast<Variable *>(previous)->linkage == Linkage::None)) {
      if (lookupInScope(d.name)) {
        fail(d.loc, "extern declaration of '" + std::string(d.name->name) + "' follows one without linkage");
        return nullptr;
      }
      previous = lookupInFile(d.name);
    }
    if (!previous)
      if (auto it = block_externals.find(d.name); it != block_externals.end())
        previous = it->second;
    if (previous) {
      if (previous->kind != DeclKind::Variable) {
        fail(d.loc, "redefinition of '" + std::string(d.name->name) + "' as different kind of symbol");
        return nullptr;
      }
      v = static_cast<Variable *>(previous);
      before = v->type;
      if (auto it = outside_bounds.find(v); it != outside_bounds.end())
        v->type = it->second;
      checkRedeclaration(*v, type, d.loc);
      if (v->type->isArray() && !failed())
        v->type = types.composite(before, type);
      if ((v->tls != TLSKind::None) != spec.is_thread)
        fail(d.loc, "thread-local declaration of '" + std::string(d.name->name) + "' does not agree with the previous");
      if (is_file && spec.storage == Storage::Static && v->linkage != Linkage::Internal)
        fail(d.loc, "static declaration of '" + std::string(d.name->name) + "' follows non-static declaration");
      if (is_file && spec.storage == Storage::None && v->linkage == Linkage::Internal)
        fail(d.loc, "non-static declaration of '" + std::string(d.name->name) + "' follows static declaration");
      if (failed())
        return nullptr;
    }
  } else if (lookupInScope(d.name)) {
    fail(d.loc, "redefinition of '" + std::string(d.name->name) + "'");
    return nullptr;
  }
  if (!v) {
    v = create<Variable>(DeclKind::Variable, d.loc, d.name, type);
    v->storage = spec.storage;
    v->tls = tls;
    v->linkage = !has_linkage ? Linkage::None : spec.storage == Storage::Static ? Linkage::Internal : Linkage::External;
    v->function = has_linkage ? nullptr : function;
    v->attrs.visibility = v->linkage == Linkage::External ? visibility : 0;
    if (has_linkage && !is_file)
      block_externals[d.name] = v;
  }
  if (has_linkage)
    noteBlockBound(*v, before);
  v->is_constexpr |= spec.is_constexpr;
  mergeAttributes(*v, spec.attrs), mergeAttributes(*v, d.attrs);
  bind(v);
  return v;
}

Function *Parser::declareFunction(DeclSpec &spec, Declarator &d) {
  if (spec.is_constexpr && !complain(spec.loc, "'constexpr' can only be used in variable declarations"))
    return nullptr;
  QualType type = d.type;
  const bool is_file = !depth();
  if (spec.attrs.is_noreturn || d.attrs.is_noreturn)
    type = types.function(type.element(), type.raw()->params, type->has_prototype, type->is_variadic, true);
  Decl *previous = is_file ? lookupInScope(d.name) : lookup(d.name);
  if (previous && !is_file && previous->kind != DeclKind::Function) {
    if (lookupInScope(d.name)) {
      fail(d.loc, "redefinition of '" + std::string(d.name->name) + "' as different kind of symbol");
      return nullptr;
    }
    previous = lookupInFile(d.name);
  }
  if (!previous)
    if (auto it = block_externals.find(d.name); it != block_externals.end())
      previous = it->second;
  Function *f;
  if (previous) {
    if (previous->kind != DeclKind::Function) {
      fail(d.loc, "redefinition of '" + std::string(d.name->name) + "' as different kind of symbol");
      return nullptr;
    }
    f = static_cast<Function *>(previous);
    // An old-style declaration takes promoted arguments.
    checkRedeclaration(*f, type, d.loc);
    if (spec.storage == Storage::Static && f->linkage != Linkage::Internal)
      fail(d.loc, "static declaration of '" + std::string(d.name->name) + "' follows non-static declaration");
    if (failed())
      return nullptr;
  } else {
    f = create<Function>(DeclKind::Function, d.loc, d.name, type);
    f->linkage = spec.storage == Storage::Static ? Linkage::Internal : Linkage::External;
    f->attrs.visibility = f->linkage == Linkage::External ? visibility : 0;
    if (!is_file)
      block_externals[d.name] = f;
    // Another function with the name of a builtin one is itself.
    if (uint16_t id = d.name->builtin;
        id && options.builtin && f->linkage == Linkage::External && builtinInfo(id).name == d.name->name)
      if (const char *signature = builtinInfo(id).type; *signature && isCompatibleBuiltin(type, id)) {
        f->builtin = id;
        f->attrs.is_noreturn |= isNoReturn(Builtin(id));
      }
  }
  f->is_inline |= spec.is_inline;
  f->has_inline_keyword = f->is_inline;
  // C99: one declaration without inline or with extern makes the definition external. GNU: one with inline and
  // without extern does.
  f->is_extern_inline |= !spec.is_inline || spec.storage == Storage::Extern;
  f->is_gnu_external |= spec.is_inline && spec.storage != Storage::Extern;
  mergeAttributes(*f, spec.attrs), mergeAttributes(*f, d.attrs);
  bind(f);
  return f;
}

// C: replaces what the initializer of a static variable reads from const variables and strings by its value.
bool Parser::foldStatic(NodeId &id) {
  const Node n = node(id);
  if (n.is(NodeKind::InitList)) {
    for (size_t i = 0; i != body->initsOf(n).size(); ++i) {
      NodeId value = body->initsOf(n)[i].value;
      if (!foldStatic(value))
        return false;
      const_cast<Init &>(body->initsOf(n)[i]).value = value;
    }
    return true;
  }
  ConstantValue v;
  if (!n.type->isScalar() || Evaluator(*body).evaluate(id, v))
    return true;
  if (!foldConst(id, v))
    return failTo(n.loc, "initializer element is not a compile-time constant");
  id = constantNode(v, n.type.unqualified(), n.loc);
  return true;
}

// `out`: the statements of a block, or null at file scope.
void Parser::parseInitializedVariable(DeclSpec &spec, Declarator &d, Variable *v, std::vector<NodeId> *out) {
  if (!checkAlignas(spec.attrs, d.attrs, v->type))
    return;
  const bool has_init = at(Tok::Equal);
  const bool is_static = !v->is_local;
  if (spec.is_constexpr) {
    if (((spec.storage == Storage::Extern || spec.is_thread) &&
         !complain(spec.loc, std::string("cannot combine with previous '") +
                                 (spec.is_thread ? "_Thread_local" : "constexpr") + "' declaration specifier")) ||
        !checkConstexprType(v->type, d.loc))
      return;
    if (!has_init)
      return fail(d.loc, "constexpr variable '" + std::string(d.name->name) +
                             "' must be initialized by a constant expression");
  }
  if (spec.is_auto_type && !has_init)
    return fail(d.loc, "declaration of a variable with a deduced type requires an initializer");
  if (!is_static) {
    bind(v);
    if (out)
      flushSizes(*out);
  }
  if (has_init) {
    next();
    if (v->linkage != Linkage::None && depth())
      return fail(d.loc, "declaration of block scope identifier with linkage cannot have an initializer");
    if (v->is_defined && !v->is_tentative)
      return fail(d.loc, "redefinition of '" + std::string(d.name->name) + "'");
    Body *outer = body;
    if (is_static && !function)
      body = &unit.globals;
    NodeId init;
    if (spec.is_auto_type) {
      init = rvalue(parseAssignment());
      if (failed())
        return;
      v->type = types.qualified(typeOf(init).unqualified(), v->type.quals());
      is_exact = spec.is_constexpr;
      init = convertInitializer(init, v->type);
      is_exact = false;
    } else {
      QualType type = v->type;
      flexible_end = 0;
      is_exact = spec.is_constexpr;
      init = parseInitializer(type, d.loc);
      is_exact = false;
      v->type = type;
      v->flexible_end = flexible_end;
      if (flexible_end && !is_static)
        return fail(d.loc, "initialization of a flexible array member of a local variable");
    }
    if (!failed() && is_static && !spec.is_constexpr)
      foldStatic(init);
    const Body *init_body = std::exchange(body, outer);
    if (failed())
      return;
    if (spec.is_constexpr) {
      v->init = init, v->body = init_body;
      if (!checkConstant(*v))
        return;
      init = v->init;
    }
    if (!is_static) {
      if (!requireComplete(v->type, d.loc, "variable has incomplete type"))
        return;
      out->push_back(declareNode(v, init, d.loc));
      if (v->type.isConst())
        v->init = init, v->body = init_body;
      return;
    }
    v->init = init;
    v->body = init_body;
    v->is_defined = true;
    v->is_tentative = false;
    if (v->linkage != Linkage::None)
      unit.definitions.push_back(v);
    return;
  }
  if (!is_static) {
    if (v->type->isFunction() || (!isComplete(v->type) && !isVariable(v->type)))
      return fail(d.loc, "variable has incomplete type '" + print(v->type) + "'");
    out->push_back(declareNode(v, NodeId::None, d.loc));
    return;
  }
  if (spec.storage == Storage::Extern || !v->attrs.rare->alias.empty()) {
    if (!v->attrs.rare->alias.empty())
      unit.definitions.push_back(v);
    return;
  }
  if (v->linkage == Linkage::None) {
    if (!requireComplete(v->type, d.loc, "variable has incomplete type"))
      return;
    v->is_defined = true;
    return;
  }
  if (!v->is_defined) {
    v->is_defined = v->is_tentative = true;
    unit.definitions.push_back(v);
  }
}

void Parser::parseLocalDeclaration(std::vector<NodeId> &out) {
  if (is_cxx)
    return parseLocalDeclarationCXX(out);
  if (parseStaticAssert())
    return;
  DeclSpec spec;
  parseSpecifiers(spec);
  if (failed())
    return;
  if (at(Tok::Semi)) {
    if (!checkEmptyDeclaration(spec))
      return;
    flushSizes(out);
    next();
    return;
  }
  do {
    Declarator d;
    d.loc = t->loc;
    folds_bounds = spec.storage == Storage::Static || spec.storage == Storage::Extern;
    parseDeclarator(spec.type, d);
    folds_bounds = false;
    if (failed())
      return;
    if (spec.storage == Storage::Typedef) {
      flushSizes(out);
      declareTypedef(spec, d);
      continue;
    }
    if (d.type->isFunction()) {
      pending_sizes.clear();
      Function *f = declareFunction(spec, d);
      if (f && at(Tok::LBrace))
        unsupported(d.loc, "function inside of a function");
      continue;
    }
    if (spec.is_implicit_int && !options.implicit_int)
      return fail(d.loc, "expected a type");
    if (Variable *v = declareVariable(spec, d))
      parseInitializedVariable(spec, d, v, &out);
  } while (!failed() && accept(Tok::Comma));
  expect(Tok::Semi);
}

void Parser::parseExternalDeclaration() {
  if (accept(Tok::Semi) || parseStaticAssert())
    return;
  if (at(Tok::Asm)) {
    next();
    unit.assembler.push_back(attributeString());
    return expect(Tok::Semi);
  }
  body = function_body.get();
  body->clear();
  pending_sizes.clear();
  DeclSpec spec;
  parseSpecifiers(spec);
  if (failed() || (at(Tok::Semi) && !checkEmptyDeclaration(spec)) || accept(Tok::Semi))
    return;
  bool is_first = true;
  do {
    Declarator d;
    d.loc = t->loc;
    parseDeclarator(spec.type, d);
    if (failed())
      return;
    if (spec.is_implicit_int && !options.implicit_int)
      return failWithoutType(d);
    if (spec.storage == Storage::Typedef) {
      if (d.type->isFunction() && at(Tok::LBrace))
        return fail(d.loc, "function definition declared 'typedef'");
      declareTypedef(spec, d);
      continue;
    }
    if (d.type->isFunction()) {
      const bool is_definition =
          is_first && d.has_params && (at(Tok::LBrace) || (!at(Tok::Semi) && !at(Tok::Comma) && !at(Tok::Equal)));
      if (is_definition && (!at(Tok::LBrace) || !d.old_style_names.empty())) {
        ScopeGuard guard(*this);
        parseOldStyleParameters(d);
      }
      Function *f = declareFunction(spec, d);
      if (!f)
        return;
      if (is_definition)
        return parseFunctionBody(*f, d);
      if (!f->attrs.rare->alias.empty())
        unit.definitions.push_back(f);
      continue;
    }
    if (Variable *v = declareVariable(spec, d))
      parseInitializedVariable(spec, d, v, nullptr);
    is_first = false;
  } while (!failed() && accept(Tok::Comma));
  expect(Tok::Semi);
}

//===----------------------------------------------------------------------===//
// Functions
//===----------------------------------------------------------------------===//

// Whether another file has the definition that programs use.
bool Parser::isInlineOnly(const Function &f) const {
  const bool is_gnu = options.gnu89_inline || f.attrs.gnu_inline;
  return f.linkage == Linkage::External && f.is_inline && !(is_gnu ? f.is_gnu_external : f.is_extern_inline);
}

// Whether the definition of a function that others define too calls the same symbol, perhaps as __builtin_NAME.
bool Parser::callsItself(const Function &f, const Body &b) const {
  // Empty for a mangled name.
  auto symbol = [&](const Function &g) -> std::string_view {
    return !g.attrs.rare->asm_name.empty() ? g.attrs.rare->asm_name : is_cxx && !g.is_extern_c ? "" : g.name->name;
  };
  const std::string_view name = symbol(f);
  if (name.empty())
    return false;
  return std::any_of(b.nodes.begin(), b.nodes.end(), [&](const Node &n) {
    if (n.is(NodeKind::BuiltinCall)) {
      const std::string_view callee = builtinInfo(n.extra).name;
      return callee.starts_with("__builtin_") && callee.substr(10) == name;
    }
    // A function that calls itself by its own name is an ordinary recursive one.
    return n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Function && n.decl != &f &&
           symbol(static_cast<const Function &>(*n.decl)) == name;
  });
}

bool Parser::isEmittedAtOnce(const Function &f) const {
  if (f.attrs.used || f.attrs.is_constructor || f.attrs.is_destructor)
    return true;
  return f.linkage == Linkage::External && !f.is_available_externally;
}

// From the opening brace on, into function_body.
void Parser::readBody(Function &f, const Declarator &d) {
  if (f.attrs.needs_extension)
    return unsupported(f.loc, "attribute 'target'");
  function = &f;
  std::vector<NodeId> statements;
  flushSizes(statements);
  enterScope();
  for (Variable *p : f.params)
    if (p->name)
      bind(p);
  for (const auto &[x, is_tag] : d.declared_in_params)
    bind(x, is_tag);
  parseBody(f, statements);
  leaveScope();
  function = nullptr;
  if (!failed())
    client.check(f, *function_body);
}

void Parser::parseFunctionBody(Function &f, Declarator &d) {
  if (f.is_defined && !f.is_available_externally)
    return fail(d.loc, "redefinition of '" + nameOf(f) + "'");
  // GNU: the definition replaces an inline one.
  if (std::exchange(f.is_available_externally, false)) {
    std::erase(deferred, &f);
    delete std::exchange(f.body, nullptr);
  }
  if (!is_cxx && !d.type->has_prototype && d.params.empty() && f.type->has_prototype && !f.type->params.empty())
    return fail(d.loc, "conflicting types for '" + nameOf(f) + "'");
  if (!d.old_style_names.empty()) {
    // The declared types are those of the parameters, which arrive promoted.
    if (d.type->params.empty() && f.type->has_prototype && f.type->params.size() != d.params.size())
      return fail(d.loc, "the number of parameters differs from that of the previous declaration");
    f.is_old_style = true;
  }
  QualType result = f.type.element();
  if (!result->isVoid() && !requireComplete(result, d.loc))
    return;
  for (Variable *p : d.params)
    if (!requireComplete(p->type, p->loc))
      return;
  f.params = arena.copy(std::span<Variable *const>(d.params.data(), d.params.size()));
  f.loc = d.loc;
  f.body_loc = t->loc;
  const bool was_defined = f.is_defined;
  f.is_defined = true;
  f.is_static_storage = f.linkage == Linkage::Internal;
  if (!was_defined)
    unit.definitions.push_back(&f);

  if ((f.attrs.is_target || f.attrs.always_inline) && f.linkage == Linkage::Internal && pending_sizes.empty() &&
      d.declared_in_params.empty() && !isEmittedAtOnce(f)) {
    // Most of the many functions for single instructions are not used.
    f.body_token = indexOf(t);
    t = afterBracket(t);
    deferred.push_back(&f);
    return;
  }
  readBody(f, d);
  if (failed())
    return;
  // Whether it is external is known at the end of the file: a later declaration may say so.
  f.is_available_externally = isInlineOnly(f);
  if (isEmittedAtOnce(f) && !diags.num_earlier) {
    client.define(f, *function_body);
    return;
  }
  // Static variables know where it is.
  f.body = function_body.release();
  function_body = std::make_unique<Body>();
  deferred.push_back(&f);
}

void Parser::parseBody(Function &f, std::vector<NodeId> &statements) {
  labels.clear(), local_labels.clear(), jumps.clear();
  regions.clear(), region = 0;
  switches.clear();
  num_loops = num_labels = 0;
  scope = 0;
  body->scopes.push({0, 0});
  const SourceLoc loc = t->loc;
  f.end_loc = tokens[t->match].loc;
  NodeId block_node = parseBlockItems(loc, 0, nullptr);
  if (failed())
    return;
  if (!statements.empty()) {
    statements.push_back(block_node);
    block_node = block(statements, 0, loc);
  }
  body->root = block_node;
  for (auto [name, label] : labels) {
    if (!label->is_defined && !complain(label->loc, "use of undeclared label '" + std::string(label->name->name) + "'"))
      return;
  }
  checkJumps();
}

void Parser::readDeferred(Function &f) {
  t = &tokens[std::exchange(f.body_token, 0)];
  body = function_body.get();
  body->clear();
  readBody(f, {});
  f.body = function_body.release();
  function_body = std::make_unique<Body>();
}

void Parser::finishUnit() {
  // Tentative definitions of arrays without a size have one element.
  for (Entity *e : unit.definitions)
    if (e->kind == DeclKind::Variable && !isComplete(e->type)) {
      if (e->type->isArray() && e->type->is_unbounded && isComplete(e->type.element()))
        e->type = types.arrayOf(e->type.element(), 1);
      else if (e->attrs.rare->alias.empty())
        return fail(e->loc, "tentative definition has type '" + print(e->type) + "' that is never completed");
    }
  for (Function *f : deferred)
    f->is_available_externally = isInlineOnly(*f);
  // A definition may use others that come before or after it.
  for (bool has_changed = true; has_changed && !failed() && !diags.num_earlier;) {
    has_changed = client.defineVariables(unit);
    for (Function *f : deferred) {
      if (f->body_token && f->is_used && !failed()) {
        readDeferred(*f);
      }
      if (!failed() && f->body && (f->is_used || isEmittedAtOnce(*f)) &&
          (!f->is_available_externally || options.inline_definitions || f->attrs.always_inline)) {
        std::unique_ptr<Body> own(std::exchange(f->body, nullptr));
        if (!f->is_available_externally || !callsItself(*f, *own))
          client.define(*f, *own);
        has_changed = true;
      }
    }
  }
  for (Function *f : deferred)
    delete std::exchange(f->body, nullptr);
  if (options.reads_all && !client.hasRefused())
    unread_bodies = deferred, checkUnreadBodies();
}
