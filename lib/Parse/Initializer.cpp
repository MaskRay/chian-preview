//===- Initializer.cpp - Braces and designators ---------------------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

// The entries of one initializer, which may have lists in it.
struct Parser::InitContext {
  std::vector<Init> entries;
  // The number of elements of the outermost array, for one without a size.
  uint64_t num_elements = 0;
};

bool Parser::isStringFor(QualType type) const {
  if (!type->isArray() || !t->is(Tok::String))
    return false;
  QualType element = type.element();
  if (!element->isInteger())
    return false;
  uint64_t size = sizeOf(element);
  for (const Token *s = t; s->is(Tok::String); ++s)
    switch (encodingOf(textOf(*s))) {
    case Encoding::Wide:
    case Encoding::UTF32:
      return size == 4;
    case Encoding::UTF16:
      return size == 2;
    default:
      break;
    }
  return size == 1;
}

// Gives an unbounded array its size, and the string the size of the array.
NodeId Parser::stringInitializer(QualType &type, NodeId string) {
  const StringLiteral literal = body->strings[uint32_t(node(string).a)];
  uint64_t count = literal.bytes.size() / literal.char_size;
  if (type->is_unbounded)
    type = types.arrayOf(type.element(), count);
  if (is_cxx && count > type->count) {
    fail(locOf(string), "initializer-string for char array is too long, array size is " + std::to_string(type->count) +
                            " but initializer has size " + std::to_string(count) +
                            " (including the null terminating character)");
    return string;
  }
  if (count != type->count) {
    std::vector<uint8_t> bytes(literal.bytes.begin(), literal.bytes.end());
    if (type->count > 1 << 20) {
      unsupported(locOf(string), "string in a large array");
      return string;
    }
    bytes.resize(type->count * literal.char_size);
    string = stringNode(bytes, types.unqualified(type).element(), locOf(string));
  }
  return string;
}

// A number in messages.
static std::string valueText(const ConstantValue &v, QualType type) {
  if (v.kind != ConstantValue::Float)
    return (isSigned(type) && __int128(v.bits) < 0 ? "-" + std::to_string(uint64_t(-v.bits))
                                                   : std::to_string(uint64_t(v.bits)));
  char text[32];
  const auto bits = uint64_t(SoftFloat(formatOf(type)).convertTo(double_format, v.bits));
  snprintf(text, sizeof text, "%e", std::bit_cast<double>(bits));
  return text;
}

// C23: no part of a constexpr variable is atomic, volatile or restrict.
bool Parser::checkConstexprType(QualType type, SourceLoc loc) {
  QualType element = type;
  while (element->isArray() && !isVariable(element))
    element = element.element();
  if (element->kind == TypeKind::Atomic || (element.quals() & (QualType::Volatile | QualType::Restrict)) ||
      isVariablyModified(element))
    return complain(loc, "constexpr variable cannot have type '" + print(type) + "'");
  return !element->isRecord() ||
         std::ranges::all_of(element->record->fields, [&](const Field *f) { return checkConstexprType(f->type, loc); });
}

NodeId Parser::convertInitializer(NodeId e, QualType type) {
  if (!is_exact || failed())
    return convert(e, type, "initializing");
  e = rvalue(e);
  const SourceLoc loc = locOf(e);
  ConstantValue v;
  if (type->isReal() && (typeOf(e)->isReal() || typeOf(e)->isComplex())) {
    const Narrowing n = typeOf(e)->isComplex() ? Narrowing::Type : narrowing(e, type, v);
    // What is no constant is an error of the whole initializer.
    if (n == Narrowing::Value || (n == Narrowing::Type && evaluate(*body, e, v)))
      complain(loc, n == Narrowing::Type
                        ? "constexpr initializer for type '" + print(type) + "' is of type '" + print(typeOf(e)) + "'"
                        : "constexpr initializer evaluates to " + valueText(v, typeOf(e)) +
                              " which is not exactly representable in type '" + print(type) + "'");
    return convert(e, type, "initializing");
  }
  e = convert(e, type, "initializing");
  if (type->isPointer() && !failed() && evaluate(*body, e, v) && (v.kind == ConstantValue::Address || v.bits))
    complain(loc, "constexpr pointer initializer is not null");
  return e;
}

void Parser::addInit(InitContext &c, QualType type, uint64_t offset, const Field *bit_field, NodeId value) {
  if (failed())
    return;
  if (node(value).is(NodeKind::InitList)) {
    // The entries of a list that has a type of its own, as of a compound literal, move here.
    for (const Init &i : std::vector<Init>(body->initsOf(node(value)).begin(), body->initsOf(node(value)).end()))
      c.entries.push_back({offset + i.offset, i.value, i.bit_field});
    return;
  }
  if (!type->isArray())
    value = convertInitializer(value, type);
  c.entries.push_back({offset, value, bit_field});
}

// Initializes the object from `first`, or the next expression, or as many as its parts take.
void Parser::initObject(InitContext &c, QualType type, uint64_t offset, const Field *bit_field, NodeId first) {
  if (failed())
    return;
  if (first == NodeId::None) {
    if (at(Tok::LBrace)) {
      if (type->isAggregate() || type->isVector())
        return parseInitList(c, type, offset);
      // A scalar in braces.
      const Token *end = &tokens[t->match];
      next();
      if (!at(Tok::RBrace))
        initObject(c, type, offset, bit_field, NodeId::None);
      while (accept(Tok::Comma) && t != end && !failed())
        parseAssignment();
      return expect(Tok::RBrace);
    }
    if (isStringFor(type))
      return addInit(c, type, offset, nullptr, stringInitializer(type, parseString()));
    first = parseAssignment();
    if (failed())
      return;
  }
  QualType from = typeOf(first);
  if (type->isAggregate()) {
    bool is_whole = type->isRecord() && from->isRecord() && types.areCompatible(type.unqualified(), from.unqualified());
    // GNU: an array from a compound literal.
    if (type->isArray() && from->isArray() && node(first).is(NodeKind::CompoundLiteral) &&
        types.areCompatible(types.unqualified(type), types.unqualified(from)))
      return addInit(c, type, offset, nullptr, node(first).a);
    if (type->isArray() && node(first).is(NodeKind::String) && sizeOf(type.element()) == sizeOf(from.element()) &&
        type.element()->isInteger())
      return addInit(c, type, offset, nullptr, stringInitializer(type, first));
    if (!is_whole)
      return parseInitElements(c, type, offset, /*has_braces=*/false, first);
  }
  if (type->isVector() && !from->isVector())
    return parseInitElements(c, type, offset, /*has_braces=*/false, first);
  addInit(c, type, offset, bit_field, first);
}

void Parser::parseInitList(InitContext &c, QualType type, uint64_t offset) {
  next();
  if (isStringFor(type)) {
    // char s[] = {"abc"};
    NodeId string = parseString();
    accept(Tok::Comma);
    expect(Tok::RBrace);
    if (!failed())
      addInit(c, type, offset, nullptr, stringInitializer(type, string));
    if (type->isArray())
      c.num_elements = type->count;
    return;
  }
  if (at(Tok::RBrace)) {
    next();
    return;
  }
  parseInitElements(c, type, offset, /*has_braces=*/true, NodeId::None);
  accept(Tok::Comma);
  if (!at(Tok::RBrace) && !failed()) {
    // clang only warns about elements that are too many.
    while (!at(Tok::RBrace) && !failed()) {
      if (at(Tok::LBrace))
        t = afterBracket(t);
      else
        parseAssignment();
      if (!accept(Tok::Comma))
        break;
    }
  }
  if (!at(Tok::RBrace))
    return fail(t->loc, "expected '}' after the initializers");
  next();
}

// Whether another element follows, after the comma.
static bool continues(const Token *t) { return t->is(Tok::Comma) && !t[1].is(Tok::RBrace); }

// The array at the end of a structure, whose length the initializer gives.
void Parser::initFlexible(InitContext &c, QualType type, uint64_t offset) {
  c.num_elements = 0;
  initObject(c, type, offset, nullptr, NodeId::None);
  if (!c.entries.empty() && typeOf(c.entries.back().value)->isArray())
    c.num_elements = typeOf(c.entries.back().value)->count;
  flexible_end = offset + c.num_elements * sizeOf(type.element());
}

void Parser::parseInitElements(InitContext &c, QualType type, uint64_t offset, bool has_braces, NodeId first) {
  auto at_designator = [&] {
    return at(Tok::Dot) || at(Tok::LBracket) || (at(Tok::Identifier) && peek().is(Tok::Colon));
  };
  if (type->isRecord()) {
    const Record &r = *type->record;
    if (!requireComplete(type, t->loc))
      return;
    size_t index = 0;
    bool is_first = true;
    for (;;) {
      if (has_braces && at_designator()) {
        if (at(Tok::LBracket))
          return fail(t->loc, "array designator in the initializer of a structure");
        accept(Tok::Dot);
        std::vector<const Field *> path;
        if (!at(Tok::Identifier) || !findField(r, t->ident, path))
          return fail(t->loc, "no such field in '" + print(type) + "'");
        next();
        accept(Tok::Colon);
        index = path[0]->index;
        if (r.is_union && !is_first)
          removeInits(c, offset, r.size);
        // Fields of records without a name.
        uint64_t at_offset = offset;
        QualType inner = type;
        for (const Field *f : path)
          at_offset += f->offset, inner = f->type;
        const Field *bits = path.back()->is_bit_field ? path.back() : nullptr;
        if (bits)
          at_offset -= bits->offset;
        if (inner->isArray() && inner->is_unbounded && accept(Tok::Equal))
          initFlexible(c, inner, at_offset);
        else
          parseDesignated(c, inner, at_offset, bits);
        if (path.size() > 1 && !path[0]->type->record->is_union && continues(t) && !t[1].is(Tok::Dot)) {
          // What follows goes on inside of it.
          return unsupported(t->loc, "initializer after a designator into an unnamed structure");
        }
      } else {
        while (index != r.fields.size() &&
               ((!r.fields[index]->name && !r.fields[index]->is_anonymous) ||
                (!has_braces && r.fields[index]->type->isArray() && r.fields[index]->type->is_unbounded)))
          ++index;
        if (index == r.fields.size()) {
          // Nothing took the expression: an empty structure.
          if (first != NodeId::None && is_first)
            c.entries.push_back({offset, toVoid(first), nullptr});
          return;
        }
        const Field *f = r.fields[index];
        QualType field_type = f->type;
        if (field_type->isArray() && field_type->is_unbounded) {
          initFlexible(c, field_type, offset + f->offset);
        } else {
          initObject(c, field_type, offset + (f->is_bit_field ? 0 : f->offset), f->is_bit_field ? f : nullptr, first);
        }
      }
      first = NodeId::None;
      is_first = false;
      if (failed())
        return;
      index = r.is_union ? r.fields.size() : index + 1;
      if (!continues(t))
        return;
      const bool next_is_designator =
          t[1].is(Tok::Dot) || t[1].is(Tok::LBracket) || (t[1].is(Tok::Identifier) && t[2].is(Tok::Colon));
      if (next_is_designator ? !has_braces : !hasMoreFields(r, index, has_braces))
        return;
      next();
    }
  }

  QualType element = type.element();
  if (!requireComplete(element, t->loc))
    return;
  const uint64_t size = sizeOf(element);
  const bool is_open = type->isArray() && type->is_unbounded;
  uint64_t index = 0;
  for (;;) {
    if (has_braces && at_designator()) {
      if (!accept(Tok::LBracket))
        return fail(t->loc, "field designator in the initializer of an array");
      __int128 begin = 0, end = 0;
      parseConstant(begin, "an array designator");
      end = begin;
      if (accept(Tok::Ellipsis))
        parseConstant(end, "an array designator");
      expect(Tok::RBracket);
      if (failed())
        return;
      if (begin < 0 || end < begin || (!is_open && uint64_t(end) >= type->count))
        return fail(t->loc, "array designator index is out of bounds");
      if (end - begin > 1 << 20)
        return unsupported(t->loc, "large range of designators");
      if (!at(Tok::Dot) && !at(Tok::LBracket))
        removeInits(c, offset + uint64_t(begin) * size, uint64_t(end - begin + 1) * size);
      size_t first_entry = c.entries.size();
      parseDesignated(c, element, offset + uint64_t(begin) * size, nullptr);
      size_t last_entry = c.entries.size();
      if (end != begin && !failed())
        for (uint64_t i = begin + 1; i <= uint64_t(end); ++i)
          for (size_t e = first_entry; e != last_entry; ++e) {
            Init entry = c.entries[e];
            entry.offset += (i - uint64_t(begin)) * size;
            c.entries.push_back(entry);
          }
      index = end;
    } else {
      if (!is_open && index >= type->count) {
        if (first != NodeId::None)
          c.entries.push_back({offset, toVoid(first), nullptr});
        return;
      }
      initObject(c, element, offset + index * size, nullptr, first);
    }
    first = NodeId::None;
    if (failed())
      return;
    ++index;
    if (is_open)
      c.num_elements = std::max(c.num_elements, index);
    if (!continues(t))
      return;
    const bool next_is_designator =
        t[1].is(Tok::Dot) || t[1].is(Tok::LBracket) || (t[1].is(Tok::Identifier) && t[2].is(Tok::Colon));
    if (next_is_designator ? !has_braces : !is_open && index >= type->count)
      return;
    next();
  }
}

bool Parser::hasMoreFields(const Record &r, size_t index, bool has_braces) const {
  for (; index < r.fields.size(); ++index) {
    const Field *f = r.fields[index];
    if ((f->name || f->is_anonymous) && (has_braces || !f->type->isArray() || !f->type->is_unbounded))
      return true;
  }
  return false;
}

void Parser::removeInits(InitContext &c, uint64_t offset, uint64_t size) {
  std::erase_if(c.entries, [&](const Init &i) {
    uint64_t begin = i.offset + (i.bit_field ? i.bit_field->offset : 0);
    return begin >= offset && begin < offset + size;
  });
}

// After the first designator: the rest of them and the value.
void Parser::parseDesignated(InitContext &c, QualType type, uint64_t offset, const Field *bit_field) {
  // GNU: "[1] 2" and "x: 3".
  bool needs_equal = t[-1].is(Tok::Identifier);
  while (!failed() && (at(Tok::Dot) || at(Tok::LBracket))) {
    needs_equal = true;
    if (accept(Tok::Dot)) {
      std::vector<const Field *> path;
      if (!at(Tok::Identifier) || !type->isRecord() || !requireComplete(type, t->loc) ||
          !findField(*type->record, t->ident, path))
        return fail(t->loc, "no such field in '" + print(type) + "'");
      next();
      for (const Field *f : path) {
        bit_field = f->is_bit_field ? f : nullptr;
        offset += bit_field ? 0 : f->offset;
        type = f->type;
      }
      continue;
    }
    next();
    __int128 begin = 0;
    parseConstant(begin, "an array designator");
    if (at(Tok::Ellipsis))
      return unsupported(t->loc, "range in a nested designator");
    expect(Tok::RBracket);
    if (failed())
      return;
    if (!type->isArray() || begin < 0 || uint64_t(begin) >= type->count)
      return fail(t->loc, "array designator index is out of bounds");
    type = type.element();
    offset += uint64_t(begin) * sizeOf(type);
  }
  if (!accept(Tok::Equal) && needs_equal)
    return fail(t->loc, "expected '=' or another designator");
  // It replaces what was said about the object or its parts before.
  if (bit_field)
    std::erase_if(c.entries, [&](const Init &i) { return i.offset == offset && i.bit_field == bit_field; });
  else if (isComplete(type))
    removeInits(c, offset, sizeOf(type));
  initObject(c, type, offset, bit_field, NodeId::None);
}

NodeId Parser::parseInitializer(QualType &type, SourceLoc loc) {
  if (type->kind == TypeKind::Atomic)
    return convert(parseAssignment(), type, "initializing");
  if (!type->isAggregate() && !type->isVector()) {
    if (!at(Tok::LBrace))
      return convertInitializer(parseAssignment(), type);
    InitContext c;
    initObject(c, type, 0, nullptr, NodeId::None);
    if (failed())
      return errorNode(loc);
    return c.entries.empty() ? cast(constant(0, types.intType(), loc), type) : c.entries[0].value;
  }
  if (isVariable(type)) {
    // C23: only {}.
    if (at(Tok::LBrace) && peek().is(Tok::RBrace)) {
      next(), next();
      return add(NodeKind::InitList, type.unqualified(), loc, NodeId::None, NodeId(body->inits.size()), NodeId(0));
    }
    fail(loc, "a variable array may not be initialized");
    return errorNode(loc);
  }
  if (!at(Tok::LBrace) && !isStringFor(type)) {
    NodeId e = parseAssignment();
    if (failed())
      return e;
    if (type->isArray()) {
      // GNU: the value of a compound literal.
      while (node(e).is(NodeKind::CompoundLiteral) && type.element()->canonical == typeOf(e).element()->canonical) {
        if (type->is_unbounded)
          type = types.arrayOf(type.element(), typeOf(e)->count);
        if (type->count == typeOf(e)->count)
          return node(e).a;
        break;
      }
      if (node(e).is(NodeKind::String))
        return stringInitializer(type, e);
      fail(loc, "array initializer must be an initializer list or string literal");
      return errorNode(loc);
    }
    return convert(e, type, "initializing");
  }
  if (!type->isArray() && !requireComplete(type, loc))
    return errorNode(loc);
  if (type->isArray() && !requireComplete(type.element(), loc))
    return errorNode(loc);
  if (isStringFor(type))
    return stringInitializer(type, parseString());

  InitContext c;
  parseInitList(c, type, 0);
  if (failed())
    return errorNode(loc);
  if (type->isArray() && type->is_unbounded)
    type = types.arrayOf(type.element(), c.num_elements);
  // The whole object from one value.
  if (c.entries.size() == 1 && !c.entries[0].bit_field && !c.entries[0].offset &&
      typeOf(c.entries[0].value)->canonical == types.unqualified(type)->canonical)
    return c.entries[0].value;
  uint32_t first = body->inits.extend(c.entries.size());
  std::copy(c.entries.begin(), c.entries.end(), body->inits.begin() + first);
  return add(NodeKind::InitList, types.unqualified(type), loc, NodeId::None, NodeId(first), NodeId(c.entries.size()));
}

NodeId Parser::parseCompoundLiteral(QualType type, SourceLoc loc) {
  if (type->isFunction() || type->isVoid() || isVariable(type)) {
    fail(loc, "compound literal has invalid type '" + print(type) + "'");
    return errorNode(loc);
  }
  const bool outer_exact = std::exchange(is_exact, false);
  NodeId init = parseInitializer(type, loc);
  is_exact = outer_exact;
  if (failed())
    return errorNode(loc);
  Variable *v = create<Variable>(DeclKind::Variable, loc, nullptr, type);
  v->is_local = function != nullptr;
  NodeId e = add(NodeKind::CompoundLiteral, type, loc, init);
  node(e).decl = v;
  node(e).flags = Node::LValue;
  if (!function) {
    v->init = init;
    v->body = body;
  }
  return e;
}
