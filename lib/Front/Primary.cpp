//===- Primary.cpp - Literals and builtin expressions ---------------------===//
#include "Front/Unit.h"
#include "Support/SoftFloat.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Numbers
//===----------------------------------------------------------------------===//

static unsigned baseOf(std::string_view text) {
  const unsigned base = prefixBase(text);
  return base ? base : text[0] == '0' ? 8 : 10;
}

// Where the suffix begins; `is_float`: the digits have a point or an exponent.
static size_t endOfDigits(std::string_view text, bool &is_float) {
  const unsigned base = prefixBase(text);
  size_t i = base ? 2 : 0;
  // The exponent is decimal: 0x1.ap3
  bool has_exponent = false;
  for (; i != text.size(); ++i) {
    const char c = text[i];
    if (c == '\'')
      continue;
    if (c == '.') {
      is_float = true;
    } else if (!has_exponent && (c | 32) == (base == 16 ? 'p' : 'e')) {
      // An exponent has a digit.
      const size_t digit = i + 1 + (i + 1 < text.size() && (text[i + 1] == '+' || text[i + 1] == '-'));
      if (digit >= text.size() || !isdigit(text[digit]))
        break;
      is_float = has_exponent = true;
      i = digit;
    } else if (!(base == 16 && !has_exponent ? isxdigit(c) : isdigit(c))) {
      break;
    }
  }
  return i;
}

std::string_view Expressions::suffixOf(std::string_view number) {
  bool is_float = false;
  return number.substr(endOfDigits(number, is_float));
}

NodeId Expressions::number(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  const std::string_view digits = textOf(cx.base[e.extent.at]);
  // Most are short and decimal.
  if (digits.size() < 10 && (digits[0] != '0' || digits.size() == 1) && std::ranges::all_of(digits, isdigit)) {
    int value = 0;
    for (const char c : digits)
      value = value * 10 + (c - '0');
    return u.nodes.literal(cx, value, u.types.intType(), loc);
  }
  const std::string source(digits);
  // Each separator is between two digits.
  for (size_t i = source.find('\''); i != std::string::npos; i = source.find('\'', i + 1)) {
    int (*const is_digit)(int) = prefixBase(source) == 16 ? isxdigit : isdigit;
    if (const bool is_start = !is_digit(source[i - 1]); is_start || !is_digit(source[i + 1]))
      return cx.fail(loc, std::string("digit separator cannot appear at ") + (is_start ? "start" : "end") +
                              " of digit sequence");
  }
  std::string text = source;
  std::erase(text, '\'');
  auto invalid = [&] { return literalOperatorOfNumber(cx, e, source, loc); };
  // The suffixes of std::complex come before those for the imaginary numbers of C.
  if (const size_t i = text.find('i'); e.name && i != text.npos && u.since(LangOptions::CXX14))
    if (const std::string suffix = text.substr(i); suffix == "i" || suffix == "il" || suffix == "if")
      return invalid();
  const unsigned prefix = prefixBase(text);
  const bool is_hex = prefix == 16, is_binary = prefix == 2;
  const bool is_float = text.find('.') != text.npos || (is_hex      ? text.find_first_of("pP")
                                                        : is_binary ? text.npos
                                                                    : text.find_first_of("eE")) != text.npos;
  size_t end = prefix ? 2 : 0;
  if (is_float) {
    for (; end != text.size(); ++end) {
      const char c = text[end];
      const bool is_exponent = (c | 32) == (is_hex ? 'p' : 'e');
      if (is_exponent && end + 1 != text.size() && (text[end + 1] == '+' || text[end + 1] == '-'))
        ++end;
      else if (!is_exponent && c != '.' && !(is_hex ? isxdigit(c) : isdigit(c)))
        break;
      if (is_exponent) {
        for (++end; end != text.size() && isdigit(text[end]);)
          ++end;
        break;
      }
    }
    TypeKind kind = TypeKind::Double;
    bool is_imaginary = false;
    std::string suffix = text.substr(end);
    for (char &c : suffix)
      c |= 32;
    for (char i : {'i', 'j'})
      if (const size_t at = suffix.find(i); at != suffix.npos)
        suffix.erase(at, 1), is_imaginary = true;
    if (suffix == "f" || suffix == "f32")
      kind = TypeKind::Float;
    else if (suffix == "l" || suffix == "f64x")
      kind = TypeKind::LongDouble;
    else if (suffix == "q" || suffix == "f128")
      kind = TypeKind::Float128;
    else if (suffix == "f16")
      kind = TypeKind::Float16;
    else if (!suffix.empty() && suffix != "f64" && suffix != "f32x")
      return invalid();
    const QualType type = u.types.get(kind);
    unsigned __int128 bits;
    if (!SoftFloat(formatOf(type)).parse(std::string_view(text).substr(0, end), bits))
      return invalid();
    const NodeId value = u.nodes.floatConstant(cx, bits, type, loc);
    if (!is_imaginary)
      return value;
    return u.nodes.add(cx, NodeKind::MakeComplex, u.types.complexOf(type), loc, u.nodes.floatConstant(cx, 0, type, loc),
                       value);
  }

  if (end == text.size())
    return cx.fail(loc, "invalid suffix '" + text.substr(1) + "' on integer constant");
  const unsigned base = baseOf(text);
  unsigned __int128 value = 0;
  bool is_too_large = false;
  for (; end != text.size(); ++end) {
    const char c = text[end];
    const unsigned digit = isdigit(c) ? c - '0' : is_hex && isxdigit(c) ? (c | 32) - 'a' + 10 : 99;
    if (digit >= base) {
      if (digit != 99)
        return invalid();
      break;
    }
    value = value * base + digit;
    is_too_large |= value >> 64 != 0;
  }
  if (isBitIntSuffix(std::string_view(text).substr(end), u.options.lang.isCXX())) {
    if (is_too_large)
      return cx.unsupported(loc, "'_BitInt' literal of more than 64 bits");
    const bool is_unsigned = text.find_first_of("uU", end) != text.npos;
    const unsigned width = std::bit_width(uint64_t(value)) + !is_unsigned;
    return u.nodes.literal(cx, value, u.types.bitInt(std::max(width, is_unsigned ? 1u : 2u), is_unsigned), loc);
  }
  // An operator can take the digits.
  if (is_too_large && !(end != text.size() && text[end] == '_'))
    return cx.fail(loc, "integer literal is too large to be represented in any integer type");
  bool is_unsigned = false, is_imaginary = false;
  unsigned num_long = 0;
  for (; end != text.size(); ++end) {
    const char c = text[end] | 32;
    if (c == 'u' && !is_unsigned)
      is_unsigned = true;
    else if (c == 'l' && !num_long)
      num_long = end + 1 != text.size() && text[end + 1] == text[end] ? (++end, 2) : 1;
    else if ((c == 'i' || c == 'j') && !is_imaginary)
      is_imaginary = true;
    else if (c == 'z' && !num_long && u.options.lang.isCXX())
      num_long = 1;
    else
      return invalid();
  }
  TypeKind kind = TypeKind::ULongLong;
  constexpr TypeKind candidates[] = {TypeKind::Int,   TypeKind::UInt,     TypeKind::Long,
                                     TypeKind::ULong, TypeKind::LongLong, TypeKind::ULongLong};
  for (unsigned i = 2 * num_long; i != std::size(candidates); ++i) {
    const bool candidate_unsigned = i & 1;
    // A decimal number without u does not become unsigned, except for one that nothing else holds.
    if (is_unsigned ? !candidate_unsigned : candidate_unsigned && base == 10 && i != 5)
      continue;
    const unsigned width = i < 2 ? 32 : 64;
    if (value >> (width - !candidate_unsigned))
      continue;
    kind = candidates[i];
    break;
  }
  if (!is_unsigned && base == 10 && value >> 63)
    kind = TypeKind::ULongLong;
  const QualType type = u.types.get(kind);
  const NodeId result = u.nodes.literal(cx, value, type, loc);
  if (!is_imaginary)
    return result;
  return u.nodes.add(cx, NodeKind::MakeComplex, u.types.complexOf(type), loc, u.nodes.constant(cx, 0, type, loc),
                     result);
}

//===----------------------------------------------------------------------===//
// Characters and strings
//===----------------------------------------------------------------------===//

NodeId Expressions::character(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  const TextLiteral literal = decodeCharacter(textOf(cx.base[e.extent.at]), u.options.lang.short_wchar);
  if (literal.error)
    return cx.fail(loc, literal.error);
  const bool is_plain = literal.encoding == lamvil::Encoding::None;
  TypeKind kind = is_plain && literal.units.size() > 1 ? TypeKind::Int : u.nodes.characterType(literal.encoding, true);
  const NodeId c = u.nodes.constant(cx, characterValue(literal, u.options.unsigned_char), u.types.get(kind), loc);
  return literal.suffix.empty() ? c : literalOperator(cx, e, literal.suffix, {&c, 1}, loc);
}

bool Expressions::decode(const Cx &cx, const ExprTree &e, TextLiteral &literal) {
  const std::span<const Token> tokens(cx.base + e.extent.first, cx.base + e.extent.last + 1);
  for (const Token &t : tokens)
    if (const lamvil::Encoding encoding =
            t.is(Tok::String) ? encodingOf(textOf(t), u.options.lang.short_wchar) : lamvil::Encoding::None;
        encoding != lamvil::Encoding::None) {
      if (literal.encoding != lamvil::Encoding::None && literal.encoding != encoding)
        return cx.failTo(t.loc, "concatenation of strings with different encodings");
      literal.encoding = encoding;
    }
  for (const Token &t : tokens)
    if (t.is(Tok::String)) {
      decodeLiteral(textOf(t), literal);
      if (literal.error)
        return cx.failTo(t.loc, literal.error);
    }
  return true;
}

bool Expressions::text(const Cx &cx, const ExprTree &e, std::string &out) {
  if (e.kind != ExprKind::String)
    return cx.failTo(cx.loc(e.extent), "expected a string");
  TextLiteral literal;
  if (!decode(cx, e, literal))
    return false;
  if (!literal.suffix.empty())
    return cx.failTo(cx.loc(e.extent), "string literal with user-defined suffix cannot be used here");
  out.assign(literal.units.begin(), literal.units.end());
  return true;
}

NodeId Expressions::string(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  TextLiteral literal;
  if (!decode(cx, e, literal))
    return Bad;
  literal.units.push_back(0);
  const unsigned size = literal.unitSize();
  std::vector<uint8_t> bytes(literal.units.size() * size);
  if (size == 1)
    std::ranges::copy(literal.units, bytes.begin());
  else
    for (size_t i = 0; i != literal.units.size(); ++i)
      memcpy(&bytes[i * size], &literal.units[i], size);
  const bool is_cxx = u.options.lang.isCXX();
  const QualType type =
      u.types.get(u.nodes.characterType(literal.encoding, !is_cxx && u.options.lang.standard == LangOptions::C23));
  const NodeId s = u.nodes.stringNode(cx, bytes, is_cxx ? type.with(QualType::Const) : type, loc);
  cx.body().strings[uint32_t(cx.node(s).a)].is_utf8 = literal.encoding == lamvil::Encoding::UTF8;
  if (literal.suffix.empty())
    return s;
  const NodeId args[] = {s, u.nodes.constant(cx, literal.units.size() - 1, u.types.sizeType(), loc)};
  return literalOperator(cx, e, literal.suffix, args, loc);
}

// The function with this body among those around.
static const Function *functionWith(const Cx &cx, const FunctionTree *body) {
  auto find = [&](const Function *f) {
    for (; f; f = f->parent ? f->parent->function : nullptr)
      if (const FunctionTree *t = as<Fn>(f)->tree; t && (t == body || t->definition == body))
        break;
    return f;
  };
  // A default argument or initializer is not one of the function that uses it.
  const Function *f = find(cx.access_function);
  if (!f && cx.access_class)
    f = find(cx.access_class->function);
  return f ? f : cx.function();
}

NodeId Expressions::functionName(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  const Function *f = e.function ? functionWith(cx, e.function) : nullptr;
  const bool is_pretty = e.op == Tok::PrettyFunction;
  std::string name;
  if (f)
    name = is_pretty ? u.builtins.prettyFunction(*f) : u.builtins.plainName(*f);
  else if (is_pretty)
    name = "top level";
  const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t *>(name.c_str()), name.size() + 1);
  return u.nodes.stringNode(cx, bytes, u.types.charType().with(QualType::Const), loc);
}

//===----------------------------------------------------------------------===//
// Literals with a suffix of the program
//===----------------------------------------------------------------------===//

bool Expressions::literalOperators(const Cx &cx, const ExprTree &e, SmallVector<Decl *> &found) {
  SmallVector<Decl *> all;
  if (e.name && !u.lookup.find(cx, *e.name, all, /*may_be_missing=*/true))
    return false;
  u.overloading.collectOverloads(all, found);
  return true;
}

// operator""x<args...>()
static NodeId callTemplates(Unit &u, const Cx &cx, std::span<Decl *const> templates, std::span<const TemplateArg> args,
                            SourceLoc loc) {
  Overloads o;
  o.decls = u.arena.copy(templates);
  o.has_args = true, o.args = u.arena.copy(args);
  SmallVector<NodeId> none;
  return u.operators.callCXX(cx, u.operators.overloadSet(cx, o, NodeId::None, 0, loc), none, loc);
}

NodeId Expressions::literalOperator(const Cx &cx, const ExprTree &e, std::string_view suffix,
                                    std::span<const NodeId> args, SourceLoc loc) {
  SmallVector<Decl *> found;
  if (anyBad(args[0]) || !literalOperators(cx, e, found))
    return Bad;
  const bool is_string = args.size() == 2;
  // [lex.ext]: the parameter has the type of the character.
  const QualType character = is_string ? QualType() : cx.typeOf(args[0]).unqualified();
  if (character)
    erase_if(found, [&](Decl *d) {
      const Function *f = d->kind == DeclKind::Function ? u.overloading.signatureOf(*d) : nullptr;
      const QualType p = f && !f->type->params.empty() ? f->type->params[0] : QualType();
      return p && !u.overloading.isSame(p.unqualified(), character);
    });
  if (found.empty())
    return cx.follow(loc, "no matching literal operator for a literal with the suffix '" + std::string(suffix) + "'",
                     {suffix});
  // template <A a> auto operator""_x(), if A can be made of the string.
  if (is_string)
    for (Decl *d : found) {
      if (d->kind != DeclKind::Template || !u.overloading.signatureOf(*d))
        continue;
      const std::span<const TemplateParam> params = as<Template>(d)->params;
      if (params.size() != 1 || params[0].kind != TemplateParam::Value || params[0].is_pack)
        continue;
      TemplateArg value;
      bool is_argument;
      {
        Attempt attempt(cx.unevaluated());
        is_argument = u.templates.valueArg(attempt.cx, args[0], &params[0], value, loc) && !attempt.failed();
      }
      if (is_argument)
        return callTemplates(u, cx, {&d, 1}, {&value, 1}, loc);
    }
  // A string can become the arguments of a template: the type of the characters, and those.
  const QualType object = cx.typeOf(args[0]);
  auto takes_string = [&](const Decl *d) {
    const Function *f = d->kind == DeclKind::Function ? u.overloading.signatureOf(*d) : nullptr;
    return f && f->type->params.size() == 2 && f->type->params[0]->isPointer() &&
           u.overloading.isReferenceRelated(f->type->params[0].element(), object.element());
  };
  SmallVector<Decl *> templates;
  if (is_string && std::ranges::none_of(found, takes_string))
    for (Decl *d : found)
      if (const Function *f = d->kind == DeclKind::Template ? u.overloading.signatureOf(*d) : nullptr;
          f && f->type->params.empty())
        templates.push_back(d);
  if (!templates.empty()) {
    const QualType character = object.element().unqualified();
    const StringLiteral text = cx.body().strings[uint32_t(cx.node(args[0]).a)];
    ArgList characters{TemplateArg::ofType(character)};
    for (size_t i = 0; i + text.char_size < text.bytes.size(); i += text.char_size) {
      uint32_t c = 0;
      memcpy(&c, &text.bytes[i], text.char_size);
      characters.push_back(TemplateArg::ofInteger(character, c));
    }
    return callTemplates(u, cx, templates, characters, loc);
  }
  Function *f =
      u.overloading.resolve(cx, found, NodeId::None, args, {}, false, "operator\"\"" + std::string(suffix), loc);
  return f ? u.operators.buildCall(cx, *f, NodeId::None, args, loc) : Bad;
}

NodeId Expressions::literalOperatorOfNumber(const Cx &cx, const ExprTree &e, const std::string &source, SourceLoc loc) {
  bool is_float = false;
  const size_t end = endOfDigits(source, is_float);
  const std::string digits = source.substr(0, end), suffix = source.substr(end);
  if (suffix.empty() || !end)
    return cx.fail(loc, "invalid number '" + source + "'");
  SmallVector<Decl *> found;
  if (!literalOperators(cx, e, found))
    return Bad;
  if (found.empty())
    return cx.fail(loc, "invalid suffix '" + suffix + "' on a literal");
  std::string plain = digits;
  std::erase(plain, '\'');
  const unsigned base = baseOf(plain), prefix_size = prefixBase(plain) ? 2 : 0;
  if (is_float && base == 16 && plain.find_first_of("pP") == plain.npos)
    return cx.fail(loc, "hexadecimal floating literal requires an exponent");
  if (!is_float && base < 10)
    for (const char c : plain.substr(prefix_size))
      if (unsigned(c - '0') >= base)
        return cx.fail(loc,
                       std::string("invalid digit '") + c + "' in " + (base == 8 ? "octal" : "binary") + " constant");
  // The only parameter of a function, or null.
  auto parameter_of = [&](const Decl *d) {
    const Function *f = d->kind == DeclKind::Function ? u.overloading.signatureOf(*d) : nullptr;
    return f && f->type->params.size() == 1 ? f->type->params[0] : QualType();
  };
  const QualType wanted = u.types.get(is_float ? TypeKind::LongDouble : TypeKind::ULongLong);
  for (Decl *d : found) {
    if (const QualType p = parameter_of(d); !p || p->canonical != wanted->canonical)
      continue;
    NodeId value;
    if (is_float) {
      unsigned __int128 bits;
      if (!SoftFloat(formatOf(wanted)).parse(plain, bits))
        break;
      value = u.nodes.floatConstant(cx, bits, wanted, loc);
    } else {
      errno = 0;
      const uint64_t n = strtoull(plain.c_str() + prefix_size, nullptr, base);
      if (errno == ERANGE)
        return cx.fail(loc, "integer literal is too large to be represented in any integer type");
      value = u.nodes.constant(cx, n, wanted, loc);
    }
    return u.operators.buildCall(cx, as<Function>(*d), NodeId::None, {&value, 1}, loc);
  }
  // As a string, or as the arguments of a template.
  for (Decl *d : found)
    if (const QualType p = parameter_of(d); p && p->isPointer()) {
      // [lex.ext]/3: a raw literal operator or a numeric literal operator template, but not both.
      if (std::ranges::any_of(found, [&](const Decl *o) {
            return o->kind == DeclKind::Template && u.overloading.signatureOf(*o) && as<Template>(o)->params[0].is_pack;
          }))
        return cx.fail(loc, "call to 'operator\"\"" + suffix + "' is ambiguous");
      const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t *>(digits.c_str()), digits.size() + 1);
      const NodeId s = u.nodes.stringNode(cx, bytes, u.types.charType().with(QualType::Const), loc);
      return u.operators.buildCall(cx, as<Function>(*d), NodeId::None, {&s, 1}, loc);
    }
  erase_if(found, [&](Decl *d) {
    return d->kind != DeclKind::Template || !u.overloading.signatureOf(*d) || as<Template>(d)->params.size() != 1;
  });
  if (!found.empty()) {
    ArgList args;
    for (char c : digits)
      args.push_back(TemplateArg::ofInteger(u.types.charType(), c));
    return callTemplates(u, cx, found, args, loc);
  }
  return cx.follow(loc, "no matching literal operator for '" + source + "'", {source});
}

//===----------------------------------------------------------------------===//
// Builtin expressions with types
//===----------------------------------------------------------------------===//

NodeId Expressions::offsetOf(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  const QualType type = u.type_trees.of(cx, *e.type);
  if (!type || !u.nodes.requireComplete(cx, type, loc))
    return Bad;
  const UnevaluatedOperand operand(u.operators, cx);
  Cx inner = operand.cx;
  inner.offsetof_object = u.nodes.dereference(inner, u.nodes.opaque(inner, u.types.pointerTo(type), loc), loc);
  NodeId object = check(inner, *e.a());
  if (object == Bad)
    return Bad;
  // The offset of a member int &r is that of the reference.
  if (const Node n = inner.node(object);
      n.is(NodeKind::Deref) && inner.node(n.a).is(NodeKind::Load) && inner.typeOf(inner.node(n.a).a)->isReference())
    object = inner.node(n.a).a;
  int64_t offset = 0;
  if (!offsetIn(inner, object, offset))
    return cx.fail(loc, "invalid operand of offsetof");
  return u.nodes.constant(cx, offset, u.types.sizeType(), loc);
}

// The place of an object in the one that an Opaque points to.
bool Expressions::offsetIn(const Cx &cx, NodeId object, int64_t &offset) {
  const Node n = cx.node(object);
  switch (n.kind) {
  case NodeKind::Deref: {
    const Node pointer = cx.node(n.a);
    if (pointer.is(NodeKind::Opaque))
      return true;
    if (pointer.is(NodeKind::PointerAdd)) {
      __int128 index = 0;
      if (!cx.node(pointer.a).is(NodeKind::Decay) || !u.constants.constantInteger(cx, pointer.b, index))
        return false;
      offset += index * sizeOf(n.type);
      return offsetIn(cx, cx.node(pointer.a).a, offset);
    }
    // [0]
    return pointer.is(NodeKind::Decay) && offsetIn(cx, pointer.a, offset);
  }
  case NodeKind::Member: {
    const auto *f = as<Field>(n.decl);
    if (f->is_bit_field)
      return false;
    offset += f->offset;
    return offsetIn(cx, n.a, offset);
  }
  case NodeKind::ToBase: {
    const BaseClass &b = cx.typeOf(n.a)->record->bases[uint32_t(n.b)];
    offset += b.offset;
    return !b.is_virtual && offsetIn(cx, n.a, offset);
  }
  default:
    return false;
  }
}

NodeId Expressions::argumentOfVAList(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  const NodeId list = check(cx, *e.a());
  const QualType type = list == Bad ? QualType() : u.type_trees.of(cx, *e.type);
  if (!type)
    return Bad;
  const NodeId address = u.builtins.vaListAddress(cx, list, loc);
  if (address == Bad || !u.nodes.requireComplete(cx, type, loc))
    return Bad;
  if (address == NodeId::None)
    return cx.fail(loc, "the first argument of va_arg is not a va_list");
  if (type->isArray())
    return cx.unsupported(loc, "va_arg of an array");
  return u.nodes.add(cx, NodeKind::VAArg, type.unqualified(), loc, address);
}

// __builtin_bit_cast, __builtin_convertvector
NodeId Expressions::builtinCast(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  const QualType type = u.type_trees.of(cx, *e.type);
  NodeId a = type ? u.operators.resolveName(cx, check(cx, *e.a())) : Bad;
  if (a == Bad)
    return Bad;
  if (e.op == Tok::BuiltinConvertVector) {
    a = u.nodes.rvalue(cx, a);
    if (a == Bad)
      return Bad;
    if (!cx.typeOf(a)->isVector() || !type->isVector() || cx.typeOf(a)->count != type->count)
      return cx.fail(loc, "invalid operands of __builtin_convertvector");
    return u.builtins.builtinNode(cx, Builtin::ConvertVector, type.unqualified(), {&a, 1}, loc);
  }
  if (!u.nodes.requireComplete(cx, type, loc) || !u.nodes.requireComplete(cx, cx.typeOf(a), loc))
    return Bad;
  if (sizeOf(type) != sizeOf(cx.typeOf(a)))
    return cx.fail(loc, "size of '__builtin_bit_cast' source type does not match destination type");
  // The bytes of the object, seen as another one.
  const QualType own = u.types.unqualified(type);
  a = u.init.objectOf(cx, cx.typeOf(a)->isRecord() || cx.typeOf(a)->isArray() ? a : u.nodes.rvalue(cx, a), loc);
  const NodeId address = u.nodes.cast(cx, u.init.addressOfObject(cx, a, loc), u.types.pointerTo(own), false);
  if (address != Bad && cx.node(address).is(NodeKind::Cast))
    cx.node(address).extra = CastOfBits;
  const NodeId r = u.nodes.add(cx, NodeKind::Load, own, loc, u.nodes.dereference(cx, address, loc));
  if (r != Bad)
    cx.node(r).extra = 1;
  return r;
}
} // namespace lamvil::front
