//===- CExpressions.cpp - Expressions whose rules in C are others ---------===//
#include "Front/References.h"
#include "Support/SoftFloat.h"

namespace lamvil::front {
// The expression behind the assignments to the sizes that its types need, from `first` on.
NodeId Expressions::withSizes(const Cx &cx, NodeId e, size_t first) {
  SmallVector<NodeId> &sizes = cx.state->pending_sizes;
  if (e == Bad || sizes.size() <= first)
    return e;
  NodeId value = u.nodes.rvalue(cx, e);
  for (size_t i = sizes.size(); i-- != first && value != Bad;)
    value = u.nodes.add(cx, NodeKind::Comma, cx.typeOf(value), cx.locOf(value), sizes[i], value);
  sizes.resize(first);
  return value;
}

NodeId Expressions::nameInC(const Cx &cx, const NameTree &n, SourceLoc loc, bool is_callee) {
  auto word = [&] { return "'" + std::string(n.id->name) + "'"; };
  if (!n.symbol) {
    const bool is_reserved = n.id->name.starts_with("__"), is_allowed = u.options.implicit_functions;
    if (u.isBroken(n.id))
      return cx.follow(loc, {});
    if (!is_callee)
      return cx.fail(loc, "use of undeclared identifier " + word());
    if (n.id->builtin && (is_reserved || is_allowed)) {
      Function *f = u.builtins.builtinFunction(n.id->builtin, n.id, loc);
      return f ? u.nodes.reference(cx, f, loc) : Bad;
    }
    if (!is_allowed)
      return is_reserved ? cx.unsupported(loc, word())
                         : cx.follow(loc, "call to undeclared function " + word(), {n.id});
    // int name(), which later declarations have to match.
    const auto it = u.unseen.find(n.id);
    if (it != u.unseen.end() && it->second->kind == DeclKind::Function)
      return u.nodes.reference(cx, it->second, loc);
    Fn *f = u.create<Fn>(DeclKind::Function, loc, n.id, u.types.function(u.types.intType(), {}, false, false));
    f->linkage = Linkage::External;
    f->is_extern_inline = f->is_extern_c = f->is_hidden = true;
    f->typed = State::Known, f->scope = &u.global_names, f->order = u.num_orders;
    u.redefineName(*f);
    u.unseen.emplace(n.id, f);
    return u.nodes.reference(cx, f, loc);
  }
  Decl *const d = u.lookup.entityOf(cx, *n.symbol);
  if (!d)
    return cx.follow(loc, "the declaration of " + word() + " is invalid");
  u.operators.checkAvailable(cx, *d, loc);
  switch (d->kind) {
  case DeclKind::EnumConstant:
    return u.nodes.constant(cx, as<EnumConstant>(d)->value, d->type, loc);
  case DeclKind::Variable:
    if (auto &v = as<Var>(*d); !u.decls.typed(v) || (!v.is_local && !u.decls.update(v)) || !v.type)
      return cx.follow(loc, "the declaration of " + word() + " is invalid");
    else if (v.alias() != NodeId::None)
      return u.operators.nameVariable(cx, v, loc);
    return u.nodes.reference(cx, d, loc);
  case DeclKind::Function:
    if (auto &f = as<Fn>(*d); !u.decls.typed(f) || !u.decls.update(f))
      return cx.follow(loc, "the declaration of " + word() + " is invalid");
    return u.nodes.reference(cx, d, loc);
  default:
    return cx.follow(loc, "unexpected type name " + word(), {n.id});
  }
}

// None: as in C++.
NodeId Expressions::checkInC(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  Nodes &nodes = u.nodes;
  switch (e.kind) {
  case ExprKind::Name:
    return nameInC(cx, *e.name, loc, /*is_callee=*/false);
  case ExprKind::Unary: {
    const NodeId a = check(cx, *e.a());
    if (e.op == Tok::Extension || a == Bad)
      return a;
    if (e.op != Tok::PlusPlus && e.op != Tok::MinusMinus)
      return nodes.unary(cx, e.op, a, loc);
    return increment(cx, e.op, a, loc, /*is_postfix=*/false);
  }
  case ExprKind::Postfix:
    return increment(cx, e.op, check(cx, *e.a()), loc, /*is_postfix=*/true);
  case ExprKind::Conditional: {
    const NodeId c = check(cx, *e.a());
    if (c == Bad)
      return Bad;
    if (!e.b())
      return nodes.conditionalOrValue(cx, c, check(cx, *e.c), loc);
    const NodeId a = check(cx, *e.b());
    return a == Bad ? Bad : nodes.conditional(cx, c, a, check(cx, *e.c), loc);
  }
  case ExprKind::Call: {
    const NodeId callee = e.a()->kind == ExprKind::Name && !isDependent(cx, e.a()->mask)
                              ? nameInC(cx, *e.a()->name, cx.loc(e.a()->extent), /*is_callee=*/true)
                              : check(cx, *e.a());
    SmallVector<NodeId> args;
    if (callee == Bad || !checkList(cx, e.list(), args))
      return Bad;
    const SourceLoc callee_loc = cx.locOf(callee);
    return nodes.call(cx, callee, args, callee_loc ? callee_loc : loc);
  }
  case ExprKind::Subscript: {
    const NodeId a = check(cx, *e.a());
    if (a == Bad || e.list().size() != 1)
      return a == Bad ? Bad : cx.fail(loc, "expected one subscript");
    const NodeId index = check(cx, *e.list()[0]);
    return index == Bad ? Bad : nodes.subscript(cx, a, index, cx.locOf(a));
  }
  case ExprKind::Member:
    return nodes.member(cx, check(cx, *e.a()), e.name->id, e.op == Tok::Arrow, loc);
  case ExprKind::Cast: {
    const size_t first_size = cx.state->pending_sizes.size();
    const QualType type = u.type_trees.of(cx, *e.type);
    const NodeId a = type ? check(cx, *e.a()) : Bad;
    if (a != Bad && type->isRecord())
      nodes.tryComplete(type);
    return a == Bad ? Bad : withSizes(cx, nodes.explicitCast(cx, a, type, loc), first_size);
  }
  case ExprKind::CompoundLiteral:
    return compoundLiteral(cx, e, loc);
  case ExprKind::Offsetof: {
    QualType type = u.type_trees.of(cx, *e.type);
    return type && nodes.requireComplete(cx, type, loc) ? offsetInC(cx, *e.a(), type, loc) : Bad;
  }
  case ExprKind::Character: {
    const std::string_view source = textOf(cx.base[e.extent.at]);
    TextLiteral literal;
    literal.encoding = encodingOf(source);
    decodeLiteral(source, literal);
    if (literal.error)
      return cx.fail(loc, literal.error);
    int64_t value = characterValue(literal);
    if (literal.encoding == lamvil::Encoding::None) {
      if (u.options.unsigned_char && literal.units.size() == 1)
        value = uint8_t(value);
      return nodes.constant(cx, value, u.types.intType(), loc);
    }
    if (literal.encoding == lamvil::Encoding::UTF8)
      value = uint8_t(value);
    return nodes.constant(cx, value, u.types.get(nodes.characterType(literal.encoding, true)), loc);
  }
  case ExprKind::BracedList:
    return cx.fail(loc, "expected expression");
  default:
    return NodeId::None;
  }
}

NodeId Expressions::increment(const Cx &cx, Tok op, NodeId e, SourceLoc loc, bool is_postfix) {
  if (!u.nodes.checkIncrement(cx, e, op, loc))
    return Bad;
  const NodeId one = u.nodes.constant(cx, 1, u.types.intType(), loc);
  return u.nodes.compoundAssign(cx, op == Tok::PlusPlus ? NodeKind::Add : NodeKind::Sub, e, one, loc, is_postfix);
}

NodeId Expressions::combineInC(const Cx &cx, Tok op, NodeId a, NodeId b, SourceLoc loc) {
  if (op == Tok::Comma) {
    b = u.nodes.rvalue(cx, b);
    a = u.nodes.toVoid(cx, a);
    return anyBad(a, b) ? Bad : u.nodes.add(cx, NodeKind::Comma, cx.typeOf(b), loc, a, b);
  }
  if (op == Tok::Equal)
    return u.nodes.assign(cx, a, b, loc);
  if (const NodeKind kind = assignmentOperator(op); kind != NodeKind::Null)
    return u.nodes.compoundAssign(cx, kind, a, b, loc);
  return u.nodes.binary(cx, operatorInfo(op).kind, a, b, loc);
}

// The offset of the part `e` of an Object with the type `type`, which becomes that of the part.
NodeId Expressions::offsetInC(const Cx &cx, const ExprTree &e, QualType &type, SourceLoc loc) {
  const QualType size_type = u.types.sizeType();
  if (e.kind == ExprKind::Object)
    return u.nodes.constant(cx, 0, size_type, loc);
  if (e.kind != ExprKind::Member && e.kind != ExprKind::Subscript)
    return cx.fail(loc, "invalid operand of offsetof");
  NodeId offset = offsetInC(cx, *e.a(), type, loc);
  if (offset == Bad)
    return Bad;
  if (e.kind == ExprKind::Member) {
    SmallVector<const Field *> path;
    if (!type->isRecord() || !u.nodes.findField(*type->record, e.name->id, path))
      return cx.fail(cx.loc(e.extent), "expected a member of '" + u.print(type) + "'");
    for (const Field *f : path) {
      if (f->is_bit_field)
        return cx.fail(loc, "cannot compute the offset of a bit-field");
      const NodeId own = u.nodes.constant(cx, f->offset, size_type, loc);
      offset = u.nodes.arithmetic(cx, NodeKind::Add, offset, own, size_type, loc);
      type = f->type;
    }
    return offset;
  }
  NodeId index = u.nodes.rvalue(cx, check(cx, *e.list()[0]));
  if (index == Bad)
    return Bad;
  if (!type->isArray() || !cx.typeOf(index)->isInteger())
    return cx.fail(loc, "invalid subscript in offsetof");
  type = type.element();
  index = u.nodes.arithmetic(cx, NodeKind::Mul, u.nodes.cast(cx, index, size_type),
                             u.nodes.constant(cx, sizeOf(type), size_type, loc), size_type, loc);
  return u.nodes.arithmetic(cx, NodeKind::Add, offset, index, size_type, loc);
}

//===----------------------------------------------------------------------===//
// Initializers
//===----------------------------------------------------------------------===//

namespace {
// Reads one initializer, which may have lists in it.
class InitializerReader {
  // The items of a list that were not read yet. The first one can be what is behind a designator.
  struct Items {
    std::span<ExprTree *const> rest;
    const ExprTree *here;
    explicit Items(std::span<ExprTree *const> list) : rest(list), here(list.empty() ? nullptr : list[0]) {}
    void next() {
      rest = rest.subspan(1);
      here = rest.empty() ? nullptr : rest[0];
    }
    bool atDesignator() const { return here && here->kind == ExprKind::Designated; }
  };

  Unit &u;
  const Cx &cx;
  const bool is_exact;
  std::vector<Init> entries;
  // The number of elements of the outermost array, for one without a size.
  uint64_t num_elements = 0;

  bool fail(SourceLoc loc, std::string message) { return cx.failTo(loc, std::move(message)); }
  bool isStringFor(QualType type, const ExprTree &e) const;
  NodeId stringInitializer(QualType &type, NodeId string);
  bool add(QualType type, uint64_t offset, const Field *bit_field, NodeId value);
  // Of an object, or its bit-field, which gets another value.
  bool remove(uint64_t offset, uint64_t size, const Field *bit_field = nullptr);
  bool split(size_t entry);
  // Initializes the object from `first`, or the next item, or as many as its parts take.
  bool object(QualType type, uint64_t offset, const Field *bit_field, Items &items, NodeId first = NodeId::None);
  bool list(QualType type, uint64_t offset, const ExprTree &e);
  bool elements(QualType type, uint64_t offset, bool has_braces, Items &items, NodeId first);
  bool members(QualType type, uint64_t offset, bool has_braces, Items &items, NodeId first);
  bool flexible(QualType type, uint64_t offset, Items &items);
  // The parts behind the first one, and the value. It is also that of `num_more` elements of `stride` bytes behind.
  bool designated(QualType type, uint64_t offset, const Field *bit_field, Items &items, uint64_t num_more = 0,
                  uint64_t stride = 0);

public:
  uint64_t flexible_end = 0;
  InitializerReader(Unit &u, const Cx &cx, bool is_exact) : u(u), cx(cx), is_exact(is_exact) {}
  NodeId read(QualType &type, const ExprTree &e, SourceLoc loc);
  NodeId convert(NodeId e, QualType type);
};
} // namespace

bool InitializerReader::isStringFor(QualType type, const ExprTree &e) const {
  if (!type->isArray() || e.kind != ExprKind::String || !type.element()->isInteger())
    return false;
  const uint64_t size = sizeOf(type.element());
  for (const Token *t = cx.base + e.extent.first; t <= cx.base + e.extent.last; ++t)
    switch (t->is(Tok::String) ? encodingOf(textOf(*t)) : lamvil::Encoding::None) {
    case lamvil::Encoding::Wide:
    case lamvil::Encoding::UTF32:
      return size == 4;
    case lamvil::Encoding::UTF16:
      return size == 2;
    default:
      break;
    }
  return size == 1;
}

// Gives an unbounded array its size, and the string the size of the array.
NodeId InitializerReader::stringInitializer(QualType &type, NodeId string) {
  if (string == Bad)
    return Bad;
  const StringLiteral literal = cx.body().strings[uint32_t(cx.node(string).a)];
  const uint64_t count = literal.bytes.size() / literal.char_size;
  if (type->is_unbounded)
    type = u.types.arrayOf(type.element(), count);
  if (count == type->count)
    return string;
  if (type->count > 1 << 20)
    return cx.unsupported(cx.locOf(string), "string in a large array");
  std::vector<uint8_t> bytes(literal.bytes.begin(), literal.bytes.end());
  bytes.resize(type->count * literal.char_size);
  return u.nodes.stringNode(cx, bytes, u.types.unqualified(type).element(), cx.locOf(string));
}

// A number in messages.
static std::string valueText(const ConstantValue &v, QualType type) {
  if (v.kind != ConstantValue::Float)
    return isSigned(type) && __int128(v.bits) < 0 ? "-" + std::to_string(uint64_t(-v.bits))
                                                  : std::to_string(uint64_t(v.bits));
  char text[32];
  const auto bits = uint64_t(SoftFloat(formatOf(type)).convertTo(double_format, v.bits));
  snprintf(text, sizeof text, "%e", std::bit_cast<double>(bits));
  return text;
}

NodeId InitializerReader::convert(NodeId e, QualType type) {
  if (!is_exact || e == Bad)
    return u.nodes.convert(cx, e, type, "initializing");
  e = u.nodes.rvalue(cx, e);
  if (e == Bad)
    return Bad;
  const SourceLoc loc = cx.locOf(e);
  const QualType from = cx.typeOf(e);
  ConstantValue v;
  if (type->isReal() && (from->isReal() || from->isComplex())) {
    using Narrowing = Initialization::Narrowing;
    const Narrowing n = from->isComplex() ? Narrowing::Type : u.init.narrowing(cx, e, type, v);
    // What is no constant is an error of the whole initializer.
    if (n == Narrowing::Type && u.constants.evaluate(cx, cx.body(), e, v))
      return cx.fail(loc, "constexpr initializer for type '" + u.print(type) + "' is of type '" + u.print(from) + "'");
    if (n == Narrowing::Value)
      return cx.fail(loc, "constexpr initializer evaluates to " + valueText(v, from) +
                              " which is not exactly representable in type '" + u.print(type) + "'");
    return u.nodes.convert(cx, e, type, "initializing");
  }
  e = u.nodes.convert(cx, e, type, "initializing");
  if (e != Bad && type->isPointer() && u.constants.evaluate(cx, cx.body(), e, v) &&
      (v.kind == ConstantValue::Address || v.bits))
    return cx.fail(loc, "constexpr pointer initializer is not null");
  return e;
}

bool InitializerReader::add(QualType type, uint64_t offset, const Field *bit_field, NodeId value) {
  if (value == Bad)
    return false;
  if (cx.node(value).is(NodeKind::InitList)) {
    // The entries of a list that has a type of its own, as of a compound literal, move here.
    for (const Init &i : cx.body().initsOf(cx.node(value)))
      entries.push_back({offset + i.offset, i.value, i.bit_field});
    return true;
  }
  if (!type->isArray() && (value = convert(value, type)) == Bad)
    return false;
  entries.push_back({offset, value, bit_field});
  return true;
}

bool InitializerReader::remove(uint64_t offset, uint64_t size, const Field *bit_field) {
  if (bit_field)
    offset += bit_field->offset;
  for (size_t k = 0; k != entries.size();) {
    const Init &i = entries[k];
    const QualType type = cx.typeOf(i.value);
    const uint64_t begin = i.offset + (i.bit_field ? i.bit_field->offset : 0),
                   end = begin + (i.bit_field      ? 1
                                  : type->isVoid() ? 0
                                                   : sizeOf(type));
    if (end <= offset || begin >= offset + size || (bit_field && i.bit_field && i.bit_field != bit_field))
      ++k;
    else if ((begin >= offset && end <= offset + size) || !(type->isRecord() || type->isArray()))
      entries.erase(entries.begin() + k);
    else if (!split(k))
      return false;
  }
  return true;
}

// Puts the members or elements of a value in its place.
bool InitializerReader::split(size_t entry) {
  const Init whole = entries[entry];
  const Node n = cx.node(whole.value);
  NodeId from = n.is(NodeKind::Load) ? n.a : NodeId::None;
  const Node object = from != NodeId::None ? cx.node(from) : Node();
  const SourceLoc loc = cx.locOf(whole.value);
  std::vector<Init> parts;
  auto load = [&](uint64_t offset, NodeId part, const Field *bit_field) {
    parts.push_back({offset, u.nodes.add(cx, NodeKind::Load, cx.typeOf(part).unqualified(), loc, part), bit_field});
  };
  if (object.is(NodeKind::CompoundLiteral) && cx.node(object.a).is(NodeKind::InitList)) {
    const std::span<const Init> own = cx.body().initsOf(cx.node(object.a));
    parts.assign(own.begin(), own.end());
  } else if (n.is(NodeKind::String)) {
    const std::span<const uint8_t> bytes = cx.body().strings[uint32_t(n.a)].bytes;
    const QualType element = n.type.element();
    for (uint64_t at = 0, size = sizeOf(element); at + size <= bytes.size(); at += size) {
      uint32_t character = 0;
      memcpy(&character, bytes.data() + at, size);
      parts.push_back({at, u.nodes.constant(cx, character, element.unqualified(), loc), nullptr});
    }
  } else {
    // It is evaluated once.
    if (from == NodeId::None || !isPure(cx.body(), from)) {
      Var *v = u.init.createLocal(cx, n.type, nullptr, loc);
      parts.push_back({0, u.stmts.declareNode(cx, v, whole.value, loc), nullptr});
      from = u.nodes.reference(cx, v, loc);
    }
    if (n.type->isArray()) {
      for (uint64_t k = 0; k != n.type->count; ++k)
        load(k * sizeOf(n.type.element()),
             u.nodes.subscript(cx, from, u.nodes.constant(cx, k, u.types.sizeType(), loc), loc), nullptr);
    } else {
      const auto fields = n.type->record->fields;
      // Of a union the largest member.
      const Field *largest = nullptr;
      for (const Field *f : fields)
        if (!f->is_bit_field && (!largest || sizeOf(f->type) > sizeOf(largest->type)))
          largest = f;
      for (const Field *f : fields)
        if ((f->name || f->is_anonymous) && (!n.type->record->is_union || f == largest))
          load(f->is_bit_field ? 0 : f->offset, u.nodes.member(cx, from, f, loc), f->is_bit_field ? f : nullptr);
    }
  }
  for (Init &i : parts)
    i.offset += whole.offset;
  entries.erase(entries.begin() + entry);
  entries.insert(entries.begin() + entry, parts.begin(), parts.end());
  return true;
}

bool InitializerReader::object(QualType type, uint64_t offset, const Field *bit_field, Items &items, NodeId first) {
  if (first == NodeId::None) {
    const ExprTree &e = *items.here;
    if (e.kind == ExprKind::BracedList) {
      items.next();
      if (type->isAggregate() || type->isVector())
        return list(type, offset, e);
      // A scalar in braces.
      Items own(e.list());
      if (own.here && !object(type, offset, bit_field, own))
        return false;
      for (; own.here; own.next())
        if (u.exprs.check(cx, *own.here) == Bad)
          return false;
      return true;
    }
    items.next();
    first = u.exprs.check(cx, e);
    if (first == Bad)
      return false;
    if (isStringFor(type, e))
      return add(type, offset, nullptr, stringInitializer(type, first));
  }
  const QualType from = cx.typeOf(first);
  if (type->isAggregate()) {
    // GNU: an array from a compound literal.
    if (type->isArray() && from->isArray() && cx.node(first).is(NodeKind::CompoundLiteral) &&
        u.types.areCompatible(u.types.unqualified(type), u.types.unqualified(from)))
      return add(type, offset, nullptr, cx.node(first).a);
    if (type->isArray() && cx.node(first).is(NodeKind::String) && sizeOf(type.element()) == sizeOf(from.element()) &&
        type.element()->isInteger())
      return add(type, offset, nullptr, stringInitializer(type, first));
    if (!type->isRecord() || !from->isRecord() || !u.types.areCompatible(type.unqualified(), from.unqualified()))
      return elements(type, offset, /*has_braces=*/false, items, first);
  }
  if (type->isVector() && !from->isVector())
    return elements(type, offset, /*has_braces=*/false, items, first);
  return add(type, offset, bit_field, first);
}

bool InitializerReader::list(QualType type, uint64_t offset, const ExprTree &e) {
  if (e.list().empty())
    return true;
  Items items(e.list());
  if (e.list().size() == 1 && isStringFor(type, *items.here)) {
    // char s[] = {"abc"};
    const NodeId string = stringInitializer(type, u.exprs.check(cx, *items.here));
    num_elements = type->count;
    return add(type, offset, nullptr, string);
  }
  if (!elements(type, offset, /*has_braces=*/true, items, NodeId::None))
    return false;
  // clang only warns about elements that are too many.
  for (; items.here; items.next())
    if (items.here->kind != ExprKind::BracedList && !items.atDesignator() && u.exprs.check(cx, *items.here) == Bad)
      return false;
  return true;
}

// The array at the end of a structure, whose length the initializer gives.
bool InitializerReader::flexible(QualType type, uint64_t offset, Items &items) {
  num_elements = 0;
  if (!object(type, offset, nullptr, items))
    return false;
  if (!entries.empty() && cx.typeOf(entries.back().value)->isArray())
    num_elements = cx.typeOf(entries.back().value)->count;
  flexible_end = offset + num_elements * sizeOf(type.element());
  return true;
}

static bool hasMoreFields(const Record &r, size_t index, bool has_braces) {
  for (; index < r.fields.size(); ++index) {
    const Field *f = r.fields[index];
    if ((f->name || f->is_anonymous) && (has_braces || !f->type->isArray() || !f->type->is_unbounded))
      return true;
  }
  return false;
}

bool InitializerReader::members(QualType type, uint64_t offset, bool has_braces, Items &items, NodeId first) {
  if (!u.nodes.requireComplete(cx, type, items.here ? cx.loc(items.here->extent) : cx.locOf(first)))
    return false;
  const Record &r = *type->record;
  size_t index = 0;
  for (bool is_first = true;; is_first = false, first = NodeId::None) {
    if (has_braces && items.atDesignator()) {
      const ExprTree &e = *items.here;
      const SourceLoc loc = cx.loc(e.extent);
      if (e.b())
        return fail(loc, "array designator in the initializer of a structure");
      SmallVector<const Field *> path;
      if (!u.nodes.findField(r, e.word, path))
        return fail(loc, "no such field in '" + u.print(type) + "'");
      u.operators.checkAvailable(cx, *path.back(), loc);
      if (u.references)
        u.references->choose(cx, loc, *path.back());
      index = path[0]->index;
      if (r.is_union && !is_first && !remove(offset, r.size))
        return false;
      // Fields of records without a name.
      uint64_t at_offset = offset;
      QualType inner = type;
      for (const Field *f : path)
        at_offset += f->offset, inner = f->type;
      const Field *bits = path.back()->is_bit_field ? path.back() : nullptr;
      if (bits)
        at_offset -= bits->offset;
      items.here = e.a();
      if (inner->isArray() && inner->is_unbounded && !items.atDesignator() ? !flexible(inner, at_offset, items)
                                                                           : !designated(inner, at_offset, bits, items))
        return false;
      // What follows goes on inside of it.
      if (path.size() > 1 && !path[0]->type->record->is_union && items.here && !items.atDesignator())
        return cx.unsupported(loc, "initializer after a designator into an unnamed structure"), false;
    } else {
      while (index != r.fields.size() &&
             ((!r.fields[index]->name && !r.fields[index]->is_anonymous) ||
              (!has_braces && r.fields[index]->type->isArray() && r.fields[index]->type->is_unbounded)))
        ++index;
      if (index == r.fields.size()) {
        // Nothing took the expression: an empty structure.
        if (first != NodeId::None && is_first)
          entries.push_back({offset, u.nodes.toVoid(cx, first), nullptr});
        return true;
      }
      const Field *f = r.fields[index];
      u.operators.checkAvailable(cx, *f, items.here ? cx.loc(items.here->extent) : cx.locOf(first));
      const bool is_valid = f->type->isArray() && f->type->is_unbounded
                                ? flexible(f->type, offset + f->offset, items)
                                : object(f->type, offset + (f->is_bit_field ? 0 : f->offset),
                                         f->is_bit_field ? f : nullptr, items, first);
      if (!is_valid)
        return false;
    }
    index = r.is_union ? r.fields.size() : index + 1;
    if (!items.here || (items.atDesignator() ? !has_braces : !hasMoreFields(r, index, has_braces)))
      return true;
  }
}

bool InitializerReader::elements(QualType type, uint64_t offset, bool has_braces, Items &items, NodeId first) {
  if (type->isRecord())
    return members(type, offset, has_braces, items, first);
  const QualType element = type.element();
  if (!u.nodes.requireComplete(cx, element, items.here ? cx.loc(items.here->extent) : cx.locOf(first)))
    return false;
  const uint64_t size = sizeOf(element);
  const bool is_open = type->isArray() && type->is_unbounded;
  for (uint64_t index = 0;;) {
    if (has_braces && items.atDesignator()) {
      const ExprTree &e = *items.here;
      const SourceLoc loc = cx.loc(e.extent);
      if (!e.b())
        return fail(loc, "field designator in the initializer of an array");
      __int128 begin = 0, end = 0;
      if (!u.exprs.constant(cx, *e.b(), begin, "an array designator"))
        return false;
      end = begin;
      if (e.c && !u.exprs.constant(cx, *e.c, end, "an array designator"))
        return false;
      if (begin < 0 || end < begin || (!is_open && uint64_t(end) >= type->count))
        return fail(loc, "array designator index is out of bounds");
      if (end - begin > 1 << 20)
        return cx.unsupported(loc, "large range of designators"), false;
      items.here = e.a();
      if (!designated(element, offset + uint64_t(begin) * size, nullptr, items, uint64_t(end - begin), size))
        return false;
      index = end;
    } else {
      if (!is_open && index >= type->count) {
        if (first != NodeId::None)
          entries.push_back({offset, u.nodes.toVoid(cx, first), nullptr});
        return true;
      }
      if (!object(element, offset + index * size, nullptr, items, first))
        return false;
    }
    first = NodeId::None;
    ++index;
    if (is_open)
      num_elements = std::max(num_elements, index);
    if (!items.here || (items.atDesignator() ? !has_braces : !is_open && index >= type->count))
      return true;
  }
}

bool InitializerReader::designated(QualType type, uint64_t offset, const Field *bit_field, Items &items,
                                   uint64_t num_more, uint64_t stride) {
  while (items.atDesignator()) {
    const ExprTree &e = *items.here;
    const SourceLoc loc = cx.loc(e.extent);
    if (!e.b()) {
      SmallVector<const Field *> path;
      if (!type->isRecord() || !u.nodes.requireComplete(cx, type, loc) ||
          !u.nodes.findField(*type->record, e.word, path))
        return fail(loc, "no such field in '" + u.print(type) + "'");
      u.operators.checkAvailable(cx, *path.back(), loc);
      if (u.references)
        u.references->choose(cx, loc, *path.back());
      for (const Field *f : path) {
        bit_field = f->is_bit_field ? f : nullptr;
        offset += bit_field ? 0 : f->offset;
        type = f->type;
      }
    } else {
      __int128 begin = 0;
      if (!u.exprs.constant(cx, *e.b(), begin, "an array designator"))
        return false;
      if (e.c)
        return cx.unsupported(loc, "range in a nested designator"), false;
      if (!type->isArray() || begin < 0 || uint64_t(begin) >= type->count)
        return fail(loc, "array designator index is out of bounds");
      type = type.element();
      offset += uint64_t(begin) * sizeOf(type);
    }
    items.here = e.a();
  }
  // It replaces what was said about the object or its parts before.
  if (bit_field || isComplete(type))
    for (uint64_t k = 0; k <= num_more; ++k)
      if (!remove(offset + k * stride, bit_field ? 1 : sizeOf(type), bit_field))
        return false;
  const size_t first_entry = entries.size();
  if (!object(type, offset, bit_field, items))
    return false;
  const std::vector<Init> own(entries.begin() + first_entry, entries.end());
  // GCC evaluates it once.
  if (num_more && std::ranges::any_of(own, [&](const Init &i) { return !isPure(cx.body(), i.value); }))
    return cx.unsupported(cx.locOf(own[0].value), "range of designators with side effects"), false;
  for (uint64_t k = 1; k <= num_more; ++k)
    for (const Init &i : own)
      entries.push_back({i.offset + k * stride, i.value, i.bit_field});
  return true;
}

NodeId InitializerReader::read(QualType &type, const ExprTree &e, SourceLoc loc) {
  const bool is_list = e.kind == ExprKind::BracedList;
  if (type->kind == TypeKind::Atomic)
    return u.nodes.convert(cx, u.exprs.check(cx, e), type, "initializing");
  if (!type->isAggregate() && !type->isVector()) {
    if (!is_list)
      return convert(u.exprs.check(cx, e), type);
    ExprTree *const only = const_cast<ExprTree *>(&e);
    Items items({&only, 1});
    if (!object(type, 0, nullptr, items))
      return Bad;
    return entries.empty() ? u.nodes.cast(cx, u.nodes.constant(cx, 0, u.types.intType(), loc), type) : entries[0].value;
  }
  if (isVariable(type)) {
    // C23: only {}.
    if (!is_list || !e.list().empty())
      return cx.fail(loc, "a variable array may not be initialized");
    return u.nodes.add(cx, NodeKind::InitList, type.unqualified(), loc, NodeId::None, NodeId(cx.body().inits.size()),
                       NodeId(0));
  }
  if (!is_list && !isStringFor(type, e)) {
    const NodeId value = u.exprs.check(cx, e);
    if (value == Bad || !type->isArray())
      return u.nodes.convert(cx, value, type, "initializing");
    const Node n = cx.node(value);
    // GNU: the value of a compound literal.
    if (n.is(NodeKind::CompoundLiteral) && n.type->isArray() &&
        type.element()->canonical == n.type.element()->canonical) {
      if (type->is_unbounded)
        type = u.types.arrayOf(type.element(), n.type->count);
      if (type->count == n.type->count)
        return n.a;
    }
    if (n.is(NodeKind::String))
      return stringInitializer(type, value);
    return cx.fail(loc, "array initializer must be an initializer list or string literal");
  }
  if (!u.nodes.requireComplete(cx, type->isArray() ? type.element() : type, loc))
    return Bad;
  if (!is_list)
    return stringInitializer(type, u.exprs.check(cx, e));
  if (!list(type, 0, e))
    return Bad;
  if (type->isArray() && type->is_unbounded)
    type = u.types.arrayOf(type.element(), num_elements);
  const QualType own = u.types.unqualified(type);
  // The whole object from one value.
  if (entries.size() == 1 && !entries[0].bit_field && !entries[0].offset &&
      cx.typeOf(entries[0].value)->canonical == own->canonical)
    return entries[0].value;
  Body &body = cx.body();
  const uint32_t first = body.inits.extend(entries.size());
  std::copy(entries.begin(), entries.end(), body.inits.begin() + first);
  return u.nodes.add(cx, NodeKind::InitList, own, loc, NodeId::None, NodeId(first), NodeId(entries.size()));
}

NodeId Expressions::initializerInC(const Cx &cx, QualType &type, const ExprTree &e, SourceLoc loc, bool is_exact) {
  InitializerReader reader(u, cx, is_exact);
  if (u.init.containsAuto(type)) {
    const NodeId value = u.nodes.rvalue(cx, check(cx, e));
    if (value == Bad)
      return Bad;
    type = u.types.qualified(cx.typeOf(value).unqualified(), type.quals());
    return reader.convert(value, type);
  }
  const NodeId value = reader.read(type, e, loc);
  cx.state->flexible_end = reader.flexible_end;
  return value;
}

NodeId Expressions::compoundLiteral(const Cx &cx, const ExprTree &e, SourceLoc loc) {
  const size_t first_size = cx.state->pending_sizes.size();
  QualType type = u.type_trees.of(cx, *e.type);
  if (!type)
    return Bad;
  if (type->isFunction() || type->isVoid() || isVariable(type))
    return cx.fail(loc, "compound literal has invalid type '" + u.print(type) + "'");
  NodeId init = initializerInC(cx, type, *e.a(), loc, /*is_exact=*/false);
  if (init == Bad)
    return Bad;
  if (!cx.node(init).is(NodeKind::InitList))
    init = withSizes(cx, init, first_size);
  Var *v = u.create<Var>(DeclKind::Variable, loc, nullptr, type);
  v->typed = v->initialized = State::Known;
  v->is_local = cx.function();
  const NodeId r = u.nodes.add(cx, NodeKind::CompoundLiteral, type, loc, init);
  cx.node(r).decl = v;
  cx.node(r).flags = Node::LValue;
  if (!v->is_local)
    v->init = init, v->body = &cx.body();
  return r;
}
} // namespace lamvil::front
